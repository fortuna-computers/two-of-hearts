/* The values of the parts: their own tables, and the rows that every part has. */
#include <inttypes.h>
#include <assert.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "driver.h"
#include "kernel.h"
#include "part_internal.h"

#define RECENT_US (10 * 60 * 1000000ull)

static atomic_bool crashed;

/* ---- The rows that nobody writes. parts_lock covers them ---- */

static const char *const phase_names[] = {
    [PART_STOPPED] = "stopped",       [PART_STARTING] = "starting", [PART_WORKING] = "working",
    [PART_RESTARTING] = "restarting", [PART_FAILED] = "failed",     NULL,
};

static const Value common_values[] = {
    { "state", VALUE_NAMED, .offset = offsetof(Part, status.phase), .names = phase_names },
    { "error", VALUE_ERROR, .offset = offsetof(Part, status.error), .help = "why it failed" },
    { "errors", VALUE_UNSIGNED, .offset = offsetof(Part, counts.errors),
      .help = "its own faults since the computer started" },
    { "restarts", VALUE_UNSIGNED, .offset = offsetof(Part, counts.restarts) },
    { "last_error", VALUE_ERROR, .offset = offsetof(Part, counts.last_error) },
    { "last_error_time", VALUE_TIME, .offset = offsetof(Part, counts.last_error_us) },
    { 0 },
};

static const Value device_values[] = {
    { "name", VALUE_TEXT, .offset = offsetof(Device, name) },
    { 0 },
};

/* A driver's Part is at its beginning, so the offsets are also from the Part. */
static_assert(offsetof(Driver, part) == 0, "the Part must come first");
static const Value driver_values[] = {
    { "devices", VALUE_LIST, .offset = offsetof(Driver, state.devices),
      .next = offsetof(Device, next), .item = device_values, .help = "what it found" },
    { 0 },
};

/* ---- Checking a table ---- */

static const Value *find_row(const Value *rows, const char *name)
{
    for (; rows && rows->type != VALUE_END; rows++)
        if (strcmp(rows->name, name) == 0)
            return rows;
    return NULL;
}

static void check_row(const Part *part, const Value *row)
{
    const char *problem = NULL;

    if (row->writable && row->change)
        problem = "is writable and also has change";
    else if (row->type == VALUE_NAMED && !row->names)
        problem = "has no names";
    else if (row->type == VALUE_LIST && !row->item)
        problem = "is a list without the rows of its items";
    else if (row->type == VALUE_LIST && (row->writable || row->change))
        problem = "is a list, which can't be changed";
    else if (row->writable && !value_can_write(row->type))
        problem = "can't be writable, because of its type";
    else if (!value_is_number(row->type) &&
             (row->min || row->max || row->normal_min || row->normal_max))
        problem = "has limits but isn't a number";
    if (problem)
        kernel_crash("part %s: value %s %s", part->name, row->name, problem);
}

static void check_item_row(const Part *part, const Value *row)
{
    if (row->type == VALUE_LIST)
        kernel_crash("part %s: value %s is a list inside a list", part->name, row->name);
    if (row->writable || row->change)
        kernel_crash("part %s: value %s is in a list, and can't be changed", part->name, row->name);
}

static void check_table(const Part *part, const Value *rows, bool of_item)
{
    for (const Value *row = rows; row && row->type != VALUE_END; row++) {
        if (!row->name || !row->name[0])
            kernel_crash("part %s: a value has no name", part->name);
        if (find_row(rows, row->name) != row)
            kernel_crash("part %s: two values have the name %s", part->name, row->name);
        check_row(part, row);
        if (of_item) {
            check_item_row(part, row);
            continue;
        }
        if (find_row(common_values, row->name))
            kernel_crash("part %s: every part has a value %s already", part->name, row->name);
        if (part->is_driver && find_row(driver_values, row->name))
            kernel_crash("part %s: every driver has a value %s already", part->name, row->name);
        if (row->type == VALUE_LIST)
            check_table(part, row->item, true);
    }
}

void part_check_values(const Part *part)
{
    check_table(part, part->values, false);
}

/* ---- Locks ---- */

void parts_crashed(void)
{
    atomic_store(&crashed, true);
}

bool part_lock(Lock *l)
{
    if (!l || atomic_load(&crashed))
        return false;
    lock(l);
    return true;
}

void part_unlock(Lock *l, bool locked)
{
    if (locked)
        unlock(l);
}

/* ---- Finding ---- */

bool part_value_at(Part *part, unsigned number, PartValue *value)
{
    const Value *const tables[] = { part->values, common_values,
                                    part->is_driver ? driver_values : NULL };

    for (size_t i = 0; i < sizeof tables / sizeof tables[0]; i++)
        for (const Value *row = tables[i]; row && row->type != VALUE_END; row++)
            if (number-- == 0) {
                *value = (PartValue){
                    .part = part,
                    .row = row,
                    .where = row->where ? row->where : (char *)part + row->offset,
                    .lock = tables[i] == part->values ? part->lock : &parts_lock,
                };
                return true;
            }
    return false;
}

bool part_value_find(Part *part, const char *name, PartValue *value)
{
    for (unsigned i = 0; part_value_at(part, i, value); i++)
        if (strcmp(value->row->name, name) == 0)
            return true;
    return false;
}

/* ---- Reading ---- */

Error part_value_read(const PartValue *value, ValueData *data)
{
    if (value->row->type == VALUE_LIST)
        return ERROR_BAD_REQUEST;

    bool locked = part_lock(value->lock);
    value_read(value->row, value->where, data);
    part_unlock(value->lock, locked);
    return OK;
}

static void read_item(const Value *rows, const char *item, ValueData *data, size_t count)
{
    for (size_t i = 0; i < count && rows[i].type != VALUE_END; i++)
        value_read(&rows[i], item + rows[i].offset, &data[i]);
}

ItemStatus part_value_item(const PartValue *list, unsigned number, ValueData *data, size_t count)
{
    const Value *row = list->row;

    if (row->type != VALUE_LIST)
        kernel_crash("part_value_item: %s of %s isn't a list", row->name, list->part->name);

    bool locked = part_lock(list->lock);
    const char *item = *(char *const *)list->where;
    for (unsigned i = 0; item && i < number && i < PART_LIST_MAX; i++)
        item = *(char *const *)(item + row->next);

    ItemStatus status = !item ? ITEM_NONE : number >= PART_LIST_MAX ? ITEM_TOO_MANY : ITEM_OK;
    if (status == ITEM_OK)
        read_item(row->item, item, data, count);
    part_unlock(list->lock, locked);
    return status;
}

/* ---- Changing ---- */

static void write_locked(const PartValue *value, const ValueData *data)
{
    bool locked = part_lock(value->lock);

    value_write(value->row, value->where, data);
    part_unlock(value->lock, locked);
}

Error part_value_change(const PartValue *value, const ValueData *data)
{
    const Value *row = value->row;
    Driver *driver = value->part->is_driver ? (Driver *)value->part : NULL;
    Error e = OK;

    if (!row->writable && !row->change)
        return ERROR_NOT_SUPPORTED;
    if (!value_allowed(row, data))
        return ERROR_BAD_REQUEST;
    if (atomic_load(&crashed)) {
        if (!row->writable)
            return ERROR_NOT_SUPPORTED;
        write_locked(value, data);
        return OK;
    }

    if (driver && (e = driver_begin(driver)) != OK)
        return e;
    if (row->change)
        e = row->change(data);
    else
        write_locked(value, data);
    if (driver)
        driver_end(driver);
    return e;
}

/* ---- What looks wrong ---- */

typedef struct {
    char *text;
    size_t size, length; /* length: of all, also what didn't fit */
} Lines;

static void add_line(Lines *lines, const char *format, ...)
    __attribute__((format(printf, 2, 3)));

static void add_line(Lines *lines, const char *format, ...)
{
    bool room = lines->length < lines->size;
    va_list args;

    va_start(args, format);
    int length = vsnprintf(room ? lines->text + lines->length : NULL,
                           room ? lines->size - lines->length : 0, format, args);
    va_end(args);
    if (length > 0)
        lines->length += (size_t)length;
}

static void add_status(Lines *lines, Part *part)
{
    PartStatus status;

    part_status(part, &status);
    if (status.phase != PART_FAILED)
        return;
    if (status.cause)
        add_line(lines, "%s: failed: %s failed\n", part->name, status.cause->name);
    else
        add_line(lines, "%s: failed: %s\n", part->name, error_text(status.error));
}

static void add_recent_error(Lines *lines, Part *part)
{
    static const Value time_row = { .name = "last_error_time", .type = VALUE_TIME };
    PartCounts counts;
    char when[VALUE_TEXT_SIZE];

    part_counts(part, &counts);
    if (counts.errors == 0 || time_now_us() - counts.last_error_us >= RECENT_US)
        return;
    value_to_text(&time_row,
                  &(ValueData){ .type = VALUE_TIME, .unsigned_number = counts.last_error_us },
                  when, sizeof when);
    add_line(lines, "%s: error %s: %s (%u since the computer started)\n", part->name, when,
             error_text(counts.last_error), counts.errors);
}

static void add_value(Lines *lines, const PartValue *value)
{
    const Value *row = value->row;
    ValueData data;
    char text[VALUE_TEXT_SIZE], limits[VALUE_TEXT_SIZE];

    if (part_value_read(value, &data) != OK || value_normal(row, &data))
        return;
    if (row->normal_min && row->normal_max)
        snprintf(limits, sizeof limits, "from %" PRId64 " to %" PRId64, row->normal_min,
                 row->normal_max);
    else if (row->normal_min)
        snprintf(limits, sizeof limits, "at least %" PRId64, row->normal_min);
    else
        snprintf(limits, sizeof limits, "at most %" PRId64, row->normal_max);
    value_to_text(row, &data, text, sizeof text);
    add_line(lines, "%s: %s is %s, normally %s\n", value->part->name, row->name, text, limits);
}

size_t part_problems(Part *part, char *text, size_t size)
{
    Lines lines = { .text = text, .size = size };
    PartValue value;

    if (size > 0)
        text[0] = '\0';
    add_status(&lines, part);
    add_recent_error(&lines, part);
    for (unsigned i = 0; part_value_at(part, i, &value); i++)
        add_value(&lines, &value);
    return lines.length;
}
