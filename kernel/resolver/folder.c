#include "resolver/folder.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "resolver/db-key.h"

#define SECOND INT64_C(1000000)
#define DAY (86400 * SECOND)

Error db_value_set_text(DbValue *value, const char *text)
{
    size_t size = strlen(text) + 1;
    bool fits = size <= value->text_size;

    value->type = DB_TEXT;
    if (fits)
        memcpy(value->text, text, size);
    value->text_size = size;
    return fits ? OK : ERROR_BAD_REQUEST;
}

/* ---- Dates ---- */

/* Days since 1970-01-01; years that begin in March make the leap day the last one. */
static int64_t days_of(int year, int month, int day)
{
    int64_t y = year - (month <= 2);
    int64_t from_march = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;

    return y * 365 + y / 4 - y / 100 + y / 400 + from_march - 719468;
}

/* From the year 1 until 9999; what is outside gets the nearest. */
void folder_date_to_text(int64_t date, char text[DATE_SIZE])
{
    int64_t first = days_of(1, 1, 1), last = days_of(10000, 1, 1) * DAY - 1;
    int month = 1;

    date = date < first * DAY ? first * DAY : date > last ? last : date;
    int64_t rest = (date % DAY + DAY) % DAY, days = (date - rest) / DAY;
    int year = 1 + (int)((days - first) / 366); /* never too far, and at most some years behind */
    while (days_of(year + 1, 1, 1) <= days)
        year++;
    while (month < 12 && days_of(year, month + 1, 1) <= days)
        month++;
    int day = (int)(days - days_of(year, month, 1)) + 1, seconds = (int)(rest / SECOND);
    snprintf(text, DATE_SIZE, "%04u-%02u-%02uT%02u:%02u:%02u.%06uZ", (unsigned)year % 10000,
             (unsigned)month % 100, (unsigned)day % 100, (unsigned)seconds / 3600 % 100,
             (unsigned)seconds / 60 % 60, (unsigned)seconds % 60, (unsigned)(rest % SECOND));
}

/* The fraction can be missing, or have fewer digits. */
bool folder_date_from_text(const char *text, int64_t *date)
{
    int year, month, day, hour, minute, second, length = 0;
    int64_t fraction = 0, unit = SECOND;

    if (strspn(text, "0123456789-:T.Z") != strlen(text) ||
        sscanf(text, "%4d-%2d-%2dT%2d:%2d:%2d%n", &year, &month, &day, &hour, &minute, &second,
               &length) != 6 || length != 19)
        return false;
    text += length;
    if (*text == '.')
        for (text++; *text >= '0' && *text <= '9'; text++) {
            unit /= 10;
            fraction += unit * (*text - '0');
        }
    if (strcmp(text, "Z") != 0 || year < 1 || month < 1 || month > 12 || day < 1 ||
        hour > 23 || minute > 59 || second > 59)
        return false;
    int64_t days = days_of(year, month, day);
    if (days >= (month == 12 ? days_of(year + 1, 1, 1) : days_of(year, month + 1, 1)))
        return false;
    *date = days * DAY + (hour * INT64_C(3600) + minute * 60 + second) * SECOND + fraction;
    return true;
}

/* ---- Keys ---- */

Error folder_split(const char *key, char *name, const char **field)
{
    /* No file has an empty name, or one with a "/". */
    if (db_key_next(&key, name, NAME_SIZE) != OK || !*name || strchr(name, '/'))
        return ERROR_FILE_BAD_NAME;
    *field = key ? key : "";
    return key && (!*key || strchr(key, '/')) ? ERROR_NOT_FOUND : OK;
}

/* ---- Details ---- */

/* Not pointers, to save memory. */
static const char type_names[][9] = {
    [RESOURCE_DATABASE] = "database", [RESOURCE_FOLDER] = "folder", [RESOURCE_STREAM] = "stream",
    [RESOURCE_BLOCK] = "block",       [RESOURCE_FILE] = "file",     [RESOURCE_LINK] = "link",
    [RESOURCE_GIVEN] = "given",
};

const char *folder_type_name(ResourceType type)
{
    return type_names[type];
}

static Error give_bool(DbValue *value, bool boolean)
{
    value->type = DB_BOOL;
    value->boolean = boolean;
    return OK;
}

/* A number of 64 bits without a sign may come out negative. */
static Error give_int(DbValue *value, uint64_t integer)
{
    value->type = DB_INT;
    value->integer = (int64_t)integer;
    return OK;
}

bool folder_is_identity(const char *field)
{
    return strcmp(field, "id") == 0 || strcmp(field, "device") == 0;
}

Error folder_get(const Details *details, const char *target, const char *field, DbValue *value)
{
    char date[DATE_SIZE];

    if (!*field) {
        value->type = DB_OBJECT;
        return OK;
    }
    if (strcmp(field, "type") == 0)
        return db_value_set_text(value, type_names[details->type]);
    if (strcmp(field, "date") == 0) {
        folder_date_to_text(details->changed, date);
        return db_value_set_text(value, date);
    }
    if (strcmp(field, "read_only") == 0)
        return give_bool(value, details->read_only);
    if (strcmp(field, "to") == 0 && target)
        return db_value_set_text(value, target);
    if (strcmp(field, "executable") == 0 && details->type == RESOURCE_FILE)
        return give_bool(value, details->executable);
    if (strcmp(field, "size") == 0 &&
        (details->type == RESOURCE_FILE || details->type == RESOURCE_BLOCK))
        return give_int(value, details->size);
    if (folder_is_identity(field) && details->id != 0)
        return give_int(value, strcmp(field, "id") == 0 ? details->id : details->device);
    return ERROR_NOT_FOUND;
}

Error folder_list_fields(const Details *details, Names *names)
{
#define OF(type) (1u << RESOURCE_##type)
    static const struct {
        const char *name;
        unsigned of; /* who has it */
    } fields[] = {
        { "type", ~0u },
        { "size", OF(FILE) | OF(BLOCK) },
        { "date", ~0u },
        { "executable", OF(FILE) },
        { "read_only", ~0u },
        { "to", OF(LINK) },
    };
#undef OF
    Error e = OK;

    names_tell(names, details);
    for (size_t i = 0; i < sizeof fields / sizeof fields[0] && e == OK; i++)
        if (fields[i].of & 1u << details->type)
            e = names_add(names, fields[i].name, NULL);
    if (e == OK && details->id != 0)
        e = names_add(names, "id", NULL);
    if (e == OK && details->id != 0)
        e = names_add(names, "device", NULL);
    return e;
}

/* ---- Changes ---- */

static Error read_bool(const DbValue *value, bool *set, bool *to)
{
    *set = true;
    *to = value->boolean;
    return value->type == DB_BOOL ? OK : ERROR_BAD_REQUEST;
}

static Error read_size(const DbValue *value, uint64_t most, uint64_t *to)
{
    if (value->type != DB_INT || value->integer < 0 || (uint64_t)value->integer > most)
        return ERROR_BAD_REQUEST;
    *to = (uint64_t)value->integer;
    return OK;
}

/* What was set of something new. */
typedef struct {
    bool type, stream_option, size, side;
} WasSet;

static Error set_type(FolderChange *c, const DbValue *value)
{
    if (value->type != DB_TEXT)
        return ERROR_BAD_REQUEST;
    c->pty = strcmp(value->text, "pty") == 0;
    if (c->pty) {
        c->type = RESOURCE_FOLDER; /* and so it tells */
        return OK;
    }
    for (size_t i = 0; i < sizeof type_names / sizeof type_names[0]; i++)
        if (i != RESOURCE_FILE && i != RESOURCE_GIVEN && strcmp(value->text, type_names[i]) == 0) {
            c->type = (ResourceType)i;
            return OK;
        }
    return ERROR_NOT_SUPPORTED; /* files are created by opening them, and res_give gives */
}

static Error set_stream_option(MemoryStreamOptions *options, const char *field,
                               const DbValue *value)
{
    uint64_t size;
    bool set;

    if (strcmp(field, "pipe") == 0)
        return read_bool(value, &set, &options->pipe);
    if (strcmp(field, "keep") == 0)
        return read_bool(value, &set, &options->keep);
    if (strcmp(field, "readers") == 0) {
        if (value->type != DB_TEXT)
            return ERROR_BAD_REQUEST;
        options->everyone = strcmp(value->text, "everyone") == 0;
        return options->everyone || strcmp(value->text, "one") == 0 ? OK : ERROR_BAD_REQUEST;
    }
    if (strcmp(field, "message") != 0 && strcmp(field, "queue") != 0)
        return ERROR_BAD_REQUEST; /* no such thing */
    Error e = read_size(value, MEMORY_STREAM_MAX, &size);
    if (e == OK)
        *(strcmp(field, "queue") == 0 ? &options->queue : &options->message) = (size_t)size;
    return e;
}

static Error read_side(const DbValue *value, int *to)
{
    uint64_t side;
    Error e = read_size(value, PTY_SIDE_MAX, &side);

    if (e != OK || side == 0)
        return ERROR_BAD_REQUEST;
    *to = (int)side;
    return OK;
}

/* One of the values that only something new can get. */
static Error set_new_field(FolderChange *c, WasSet *was_set, const char *field, const DbValue *value)
{
    if (strcmp(field, "type") == 0) {
        was_set->type = true;
        return set_type(c, value);
    }
    if (strcmp(field, "to") == 0) {
        c->target = value->text;
        return value->type == DB_TEXT ? OK : ERROR_BAD_REQUEST;
    }
    if (strcmp(field, "size") == 0) {
        was_set->size = true;
        return read_size(value, INT64_MAX, &c->size);
    }
    if (strcmp(field, "columns") == 0 || strcmp(field, "rows") == 0) {
        was_set->side = true;
        return read_side(value, *field == 'c' ? &c->columns : &c->rows);
    }
    was_set->stream_option = true;
    return set_stream_option(&c->stream, field, value);
}

/* One of the values of what is created or changed. */
static Error set_field(FolderChange *c, WasSet *was_set, const char *field, const DbValue *value)
{
    if (folder_is_identity(field))
        return ERROR_NOT_SUPPORTED;
    if (strcmp(field, "executable") == 0)
        return read_bool(value, &c->set_executable, &c->executable);
    if (strcmp(field, "read_only") == 0)
        return read_bool(value, &c->set_read_only, &c->read_only);
    if (strcmp(field, "date") == 0) {
        c->set_date = true;
        return value->type == DB_TEXT && folder_date_from_text(value->text, &c->date)
                   ? OK : ERROR_BAD_REQUEST;
    }
    return c->action == FOLDER_CREATE ? set_new_field(c, was_set, field, value)
                                      : ERROR_BAD_REQUEST; /* fixed, or no such thing */
}

static bool is_link_target(const char *text)
{
    size_t size = 0;

    for (; text[size]; size++)
        if (size == TARGET_SIZE - 1 || (unsigned char)text[size] < ' ' || text[size] == 0x7f)
            return false;
    return size > 0;
}

static Error check_new(const FolderChange *c, const WasSet *was_set)
{
    if (!was_set->type || (was_set->stream_option && c->type != RESOURCE_STREAM) ||
        (was_set->size && c->type != RESOURCE_BLOCK) || (was_set->side && !c->pty) ||
        (c->pty && (c->columns == 0 || c->rows == 0)))
        return ERROR_BAD_REQUEST;
    if (c->type == RESOURCE_LINK)
        return c->target && is_link_target(c->target) ? OK : ERROR_BAD_REQUEST;
    return c->target ? ERROR_BAD_REQUEST : OK;
}

/* All that is set of one name, one after the other. */
static Error read_values(const DbChange **changes, FolderChange *c, const char *field)
{
    WasSet was_set = { 0 };
    char *name = c->new_name; /* free here: only a move has it */
    Error e = OK;

    if (*field) {
        c->action = FOLDER_EDIT;
    } else {
        if ((*changes)->value.type != DB_OBJECT)
            return ERROR_BAD_REQUEST;
        c->action = FOLDER_CREATE;
        (*changes)++;
    }
    for (; e == OK && (*changes)->action == DB_SET; (*changes)++) {
        e = folder_split((*changes)->key, name, &field);
        if (e == OK && (!*field || strcmp(name, c->name) != 0))
            break; /* of the next one */
        if (e == OK)
            e = set_field(c, &was_set, field, &(*changes)->value);
    }
    c->new_name[0] = '\0';
    return e == OK && c->action == FOLDER_CREATE ? check_new(c, &was_set) : e;
}

Error folder_next_change(const DbChange **changes, FolderChange *c)
{
    const DbChange *now = *changes;
    const char *field;

    memset(c, 0, sizeof *c);
    if (!now->action)
        return OK;
    if (now->action == DB_COMMENT)
        return ERROR_NOT_SUPPORTED;
    Error e = folder_split(now->key, c->name, &field);
    if (e != OK)
        return e == ERROR_NOT_FOUND ? ERROR_BAD_REQUEST : e;
    if (now->action == DB_SET)
        return read_values(changes, c, field);
    if (*field)
        return ERROR_BAD_REQUEST;
    (*changes)++;
    c->action = FOLDER_REMOVE;
    if (now->action == DB_REMOVE)
        return OK;
    c->action = FOLDER_MOVE;
    c->to = now->to;
    c->replace = now->replace;
    e = folder_split(now->new_key, c->new_name, &field);
    return e == OK && *field ? ERROR_FILE_BAD_NAME : e;
}

/* The name of a key without its "~", compared as it is read. */
static bool key_is_of(const char *key, const char *name)
{
    for (; *key && *key != '/'; key++, name++) {
        char c = *key;

        if (c == '~' && key[1])
            c = *++key == '0' ? '~' : '/';
        if (c != *name)
            return false;
    }
    return !*name;
}

bool folder_changes_name(const DbChange *first, const DbChange *end, const char *name)
{
    for (; first < end; first++)
        if (key_is_of(first->key, name) ||
            (first->action == DB_MOVE && key_is_of(first->new_key, name)))
            return true;
    return false;
}
