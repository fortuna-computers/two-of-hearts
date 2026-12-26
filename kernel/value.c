/* Values: from memory to a copy, to text, and back. Knows nothing of parts. */
#include "value.h"

#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kernel.h"
#include "platform.h"

static bool is_signed(ValueType type)
{
    return type == VALUE_INT || type == VALUE_INT64;
}

static bool is_unsigned(ValueType type)
{
    return type == VALUE_UNSIGNED || type == VALUE_UNSIGNED16 || type == VALUE_UNSIGNED64;
}

bool value_is_number(ValueType type)
{
    return is_signed(type) || is_unsigned(type);
}

bool value_can_write(ValueType type)
{
    return value_is_number(type) || type == VALUE_BOOL || type == VALUE_ERROR ||
           type == VALUE_NAMED;
}

/* ---- Memory ---- */

static bool fits(const char *text)
{
    return memchr(text, '\0', VALUE_TEXT_SIZE) != NULL;
}

static void copy_text(char to[VALUE_TEXT_SIZE], const char *from)
{
    static const char mark[] = "...";

    if (!from) {
        to[0] = '\0';
    } else if (fits(from)) {
        strcpy(to, from);
    } else {
        memcpy(to, from, VALUE_TEXT_SIZE - sizeof mark);
        memcpy(to + VALUE_TEXT_SIZE - sizeof mark, mark, sizeof mark);
    }
}

size_t value_size(ValueType type)
{
    switch (type) {
    case VALUE_BOOL: return sizeof(bool);
    case VALUE_INT:
    case VALUE_NAMED: return sizeof(int);
    case VALUE_UNSIGNED: return sizeof(unsigned);
    case VALUE_UNSIGNED16: return sizeof(uint16_t);
    case VALUE_INT64:
    case VALUE_UNSIGNED64:
    case VALUE_TIME: return sizeof(uint64_t);
    case VALUE_TEXT: return 1;
    case VALUE_TEXT_POINTER: return sizeof(char *);
    case VALUE_ERROR: return sizeof(Error);
    case VALUE_END:
    case VALUE_LIST: break;
    }
    return 0;
}

void value_read(const Value *row, const void *where, ValueData *data)
{
    data->type = row->type;
    switch (row->type) {
    case VALUE_BOOL: /* as a number, since after a crash it may be neither 0 nor 1 */
        data->boolean = *(const unsigned char *)where != 0;
        return;
    case VALUE_INT: data->number = *(const int *)where; return;
    case VALUE_UNSIGNED: data->unsigned_number = *(const unsigned *)where; return;
    case VALUE_UNSIGNED16: data->unsigned_number = *(const uint16_t *)where; return;
    case VALUE_INT64: data->number = *(const int64_t *)where; return;
    case VALUE_UNSIGNED64:
    case VALUE_TIME: data->unsigned_number = *(const uint64_t *)where; return;
    case VALUE_TEXT: copy_text(data->text, where); return;
    case VALUE_TEXT_POINTER: copy_text(data->text, *(const char *const *)where); return;
    case VALUE_ERROR: data->error = *(const Error *)where; return;
    case VALUE_NAMED: data->number = *(const int *)where; return;
    case VALUE_END:
    case VALUE_LIST: break;
    }
    kernel_crash("value_read: %s can't be read as one value", row->name);
}

void value_write(const Value *row, void *where, const ValueData *data)
{
    switch (row->type) {
    case VALUE_BOOL: *(bool *)where = data->boolean; return;
    case VALUE_INT:
    case VALUE_NAMED: *(int *)where = (int)data->number; return;
    case VALUE_UNSIGNED: *(unsigned *)where = (unsigned)data->unsigned_number; return;
    case VALUE_UNSIGNED16: *(uint16_t *)where = (uint16_t)data->unsigned_number; return;
    case VALUE_INT64: *(int64_t *)where = data->number; return;
    case VALUE_UNSIGNED64: *(uint64_t *)where = data->unsigned_number; return;
    case VALUE_ERROR: *(Error *)where = data->error; return;
    default: kernel_crash("value_write: %s can't be written", row->name);
    }
}

/* ---- Limits ---- */

static int64_t count_names(const Value *row)
{
    int64_t count = 0;

    while (row->names[count])
        count++;
    return count;
}

/* Of a number. */
static bool below(const ValueData *data, int64_t limit)
{
    if (is_signed(data->type))
        return data->number < limit;
    return limit > 0 && data->unsigned_number < (uint64_t)limit;
}

static bool above(const ValueData *data, int64_t limit)
{
    if (is_signed(data->type))
        return data->number > limit;
    return limit < 0 || data->unsigned_number > (uint64_t)limit;
}

static bool fits_type(const Value *row, const ValueData *data)
{
    switch (data->type) {
    case VALUE_INT: return data->number >= INT_MIN && data->number <= INT_MAX;
    case VALUE_UNSIGNED: return data->unsigned_number <= UINT_MAX;
    case VALUE_UNSIGNED16: return data->unsigned_number <= UINT16_MAX;
    case VALUE_NAMED: return data->number >= 0 && data->number < count_names(row);
    default: return true;
    }
}

bool value_allowed(const Value *row, const ValueData *data)
{
    if (data->type != row->type || !fits_type(row, data))
        return false;
    if (!value_is_number(row->type) || (row->min == 0 && row->max == 0))
        return true;
    return !below(data, row->min) && !above(data, row->max);
}

bool value_normal(const Value *row, const ValueData *data)
{
    if (!value_is_number(row->type))
        return true;
    return !(row->normal_min != 0 && below(data, row->normal_min)) &&
           !(row->normal_max != 0 && above(data, row->normal_max));
}

/* The smallest and the largest number of the type. */
static void type_limits(ValueType type, int64_t *min, uint64_t *max)
{
    *min = 0;
    switch (type) {
    case VALUE_INT: *min = INT_MIN; *max = INT_MAX; break;
    case VALUE_INT64: *min = INT64_MIN; *max = INT64_MAX; break;
    case VALUE_UNSIGNED: *max = UINT_MAX; break;
    case VALUE_UNSIGNED16: *max = UINT16_MAX; break;
    default: *max = UINT64_MAX; break;
    }
}

static void number_wanted(const Value *row, char *text, size_t size)
{
    int64_t min;
    uint64_t max;

    type_limits(row->type, &min, &max);
    if (row->min || row->max) {
        if (row->min > min)
            min = row->min;
        /* A signed one below 0 can't go in max. */
        if (row->max < 0) {
            snprintf(text, size, "a number from %" PRId64 " to %" PRId64, min, row->max);
            return;
        }
        if ((uint64_t)row->max < max)
            max = (uint64_t)row->max;
    }
    snprintf(text, size, "a number from %" PRId64 " to %" PRIu64, min, max);
}

static void names_wanted(const Value *row, char *text, size_t size)
{
    size_t length = (size_t)snprintf(text, size, "one of:");

    for (int i = 0; row->names[i] && length < size; i++)
        length += (size_t)snprintf(text + length, size - length, " %s", row->names[i]);
}

void value_wanted(const Value *row, char *text, size_t size)
{
    switch (row->type) {
    case VALUE_BOOL:
        snprintf(text, size, "yes or no");
        break;
    case VALUE_NAMED:
        names_wanted(row, text, size);
        break;
    case VALUE_TEXT:
    case VALUE_TEXT_POINTER:
        snprintf(text, size, "a text of at most %d characters", VALUE_TEXT_SIZE - 1);
        break;
    case VALUE_ERROR:
        snprintf(text, size, "the text of an error");
        break;
    default:
        number_wanted(row, text, size);
        break;
    }
}

void value_normal_limits(const Value *row, char *text, size_t size)
{
    if (row->normal_min && row->normal_max)
        snprintf(text, size, "normally from %" PRId64 " to %" PRId64, row->normal_min,
                 row->normal_max);
    else if (row->normal_min)
        snprintf(text, size, "normally at least %" PRId64, row->normal_min);
    else if (row->normal_max)
        snprintf(text, size, "normally at most %" PRId64, row->normal_max);
    else if (size > 0)
        text[0] = '\0';
}

/* ---- To text ---- */

static void time_to_text(uint64_t us, char *text, size_t size)
{
    if (us == 0) {
        snprintf(text, size, "never");
        return;
    }
    /* Another thread may have set it after this one asked for the time. */
    int64_t age = (int64_t)(time_now_us() - us);
    uint64_t seconds = age > 0 ? (uint64_t)age / 1000000 : 0;

    if (seconds < 60)
        snprintf(text, size, "%" PRIu64 " s ago", seconds);
    else if (seconds < 60 * 60)
        snprintf(text, size, "%" PRIu64 " min ago", seconds / 60);
    else if (seconds < 24 * 60 * 60)
        snprintf(text, size, "%" PRIu64 " h ago", seconds / (60 * 60));
    else
        snprintf(text, size, "%" PRIu64 " d ago", seconds / (24 * 60 * 60));
}

void value_to_text(const Value *row, const ValueData *data, char *text, size_t size)
{
    switch (data->type) {
    case VALUE_BOOL:
        snprintf(text, size, "%s", data->boolean ? "yes" : "no");
        break;
    case VALUE_INT:
    case VALUE_INT64:
        snprintf(text, size, "%" PRId64, data->number);
        break;
    case VALUE_UNSIGNED:
    case VALUE_UNSIGNED16:
    case VALUE_UNSIGNED64:
        snprintf(text, size, "%" PRIu64, data->unsigned_number);
        break;
    case VALUE_TEXT:
    case VALUE_TEXT_POINTER:
        snprintf(text, size, "%s", data->text);
        break;
    case VALUE_ERROR:
        snprintf(text, size, "%s", error_text(data->error));
        break;
    case VALUE_TIME:
        time_to_text(data->unsigned_number, text, size);
        break;
    case VALUE_NAMED:
        if (fits_type(row, data))
            snprintf(text, size, "%s", row->names[data->number]);
        else
            snprintf(text, size, "unknown (%" PRId64 ")", data->number);
        break;
    case VALUE_END:
    case VALUE_LIST:
        kernel_crash("value_to_text: %s isn't one value", row->name);
    }
}

/* ---- From text ---- */

static bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}

/* The checks before strtoll are for what it accepts and we don't: spaces, "+", nothing at all. */
static bool parse_signed(const char *text, int64_t *number)
{
    char *end;

    if (!is_digit(text[text[0] == '-' ? 1 : 0]))
        return false;
    errno = 0;
    *number = strtoll(text, &end, 10);
    return errno == 0 && *end == '\0';
}

static bool parse_unsigned(const char *text, uint64_t *number)
{
    char *end;

    if (!is_digit(text[0]))
        return false;
    errno = 0;
    *number = strtoull(text, &end, 10);
    return errno == 0 && *end == '\0';
}

static bool parse_bool(const char *text, bool *boolean)
{
    *boolean = strcmp(text, "yes") == 0 || strcmp(text, "true") == 0;
    return *boolean || strcmp(text, "no") == 0 || strcmp(text, "false") == 0;
}

static bool parse_name(const Value *row, const char *text, int64_t *number)
{
    for (*number = 0; row->names[*number]; ++*number)
        if (strcmp(row->names[*number], text) == 0)
            return true;
    return false;
}

/* The errors go from 0 to the first one without a text of its own. */
static bool parse_error(const char *text, Error *error)
{
    const char *unknown = error_text((Error)-1);

    for (int i = 0; strcmp(error_text((Error)i), unknown) != 0; i++)
        if (strcmp(error_text((Error)i), text) == 0) {
            *error = (Error)i;
            return true;
        }
    return false;
}

/* Too long is refused, not cut. */
static bool parse_text(const char *from, char to[VALUE_TEXT_SIZE])
{
    if (!fits(from))
        return false;
    strcpy(to, from);
    return true;
}

Error value_from_text(const Value *row, const char *text, ValueData *data)
{
    bool ok = false;

    data->type = row->type;
    switch (row->type) {
    case VALUE_BOOL: ok = parse_bool(text, &data->boolean); break;
    case VALUE_INT:
    case VALUE_INT64: ok = parse_signed(text, &data->number); break;
    case VALUE_UNSIGNED:
    case VALUE_UNSIGNED16:
    case VALUE_UNSIGNED64: ok = parse_unsigned(text, &data->unsigned_number); break;
    case VALUE_TEXT:
    case VALUE_TEXT_POINTER: ok = parse_text(text, data->text); break;
    case VALUE_ERROR: ok = parse_error(text, &data->error); break;
    case VALUE_NAMED: ok = parse_name(row, text, &data->number); break;
    case VALUE_TIME:
    case VALUE_LIST:
    case VALUE_END: return ERROR_NOT_SUPPORTED;
    }
    return ok && fits_type(row, data) ? OK : ERROR_BAD_REQUEST;
}
