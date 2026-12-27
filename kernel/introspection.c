/* What is known of the parts, as flat structs. All of it comes from kernel/part.h. */
#include "introspection.h"

#include <stdio.h>
#include <string.h>

#include "part.h"

#define LENGTH(array) (sizeof(array) / sizeof(array)[0])

static_assert(LENGTH(((IntrospectionAction *)0)->arguments) == ACTION_ARGUMENTS_MAX &&
              LENGTH(((IntrospectionRequest *)0)->texts) == ACTION_ARGUMENTS_MAX,
              "all the arguments must fit");
static_assert(sizeof(((IntrospectionRequest *)0)->texts[0]) == VALUE_TEXT_SIZE,
              "any value as text must fit");

/* ---- Texts ---- */

static void copy_text(char *to, size_t size, const char *from)
{
    static const char mark[] = "...";
    size_t length = from ? strlen(from) : 0;

    if (length < size) {
        memcpy(to, from ? from : "", length + 1);
    } else {
        memcpy(to, from, size - sizeof mark);
        memcpy(to + size - sizeof mark, mark, sizeof mark);
    }
}

/* to is an array. */
#define COPY_TEXT(to, from) copy_text(to, sizeof(to), from)

/* A text of the kernel's own that will be copied to one of this size: with one byte more, so that
 * the copy sees that it must cut. */
#define TEXT_FOR(to) (sizeof(to) + 1)

/* ---- Values and arguments ---- */

static uint32_t field_type(ValueType type)
{
    switch (type) {
    case VALUE_BOOL: return INTROSPECTION_BOOL;
    case VALUE_INT:
    case VALUE_UNSIGNED:
    case VALUE_UNSIGNED16:
    case VALUE_INT64:
    case VALUE_UNSIGNED64: return INTROSPECTION_NUMBER;
    case VALUE_TEXT:
    case VALUE_TEXT_POINTER: return INTROSPECTION_TEXT;
    case VALUE_NAMED: return INTROSPECTION_CHOICE;
    case VALUE_ERROR: return INTROSPECTION_ERROR;
    case VALUE_TIME: return INTROSPECTION_TIME;
    case VALUE_LIST: return INTROSPECTION_LIST;
    case VALUE_END: break;
    }
    return 0;
}

static void write_choices(const char *const *names, char *text, size_t size)
{
    size_t length = 0;

    text[0] = '\0';
    for (int i = 0; names[i] && length < size; i++)
        length += (size_t)snprintf(text + length, size - length, "%s%s", i == 0 ? "" : "\n",
                                   names[i]);
}

static void fill_field(IntrospectionField *field, const Value *row)
{
    char wanted[TEXT_FOR(field->wanted)] = "";

    field->type = field_type(row->type);
    if (value_is_number(row->type)) {
        field->min = row->min;
        field->max = row->max;
    }
    if (row->type == VALUE_NAMED)
        write_choices(row->names, wanted, sizeof wanted);
    else if (row->type != VALUE_TIME && row->type != VALUE_LIST)
        value_wanted(row, wanted, sizeof wanted);
    COPY_TEXT(field->name, row->name);
    COPY_TEXT(field->help, row->help);
    COPY_TEXT(field->wanted, wanted);
}

static bool can_change(const Value *row)
{
    return row->writable || row->change;
}

static void copy_value(char *to, size_t size, const Value *row, const ValueData *data)
{
    char text[TEXT_FOR(char[VALUE_TEXT_SIZE])];

    value_to_text(row, data, text, sizeof text);
    copy_text(to, size, text);
}

/* ---- The operations. Each gets its answer full of zeros ---- */

static Error describe_part(Part *part, const IntrospectionRequest *request, void *to)
{
    IntrospectionPart *answer = to;
    PartStatus status;
    PartCounts counts;
    PartValue value;
    ValueData data;

    (void)request;
    part_status(part, &status);
    part_counts(part, &counts);
    COPY_TEXT(answer->name, part->name);
    COPY_TEXT(answer->cause, status.cause ? status.cause->name : NULL);
    COPY_TEXT(answer->error, error_text(status.error));
    COPY_TEXT(answer->last_error, error_text(counts.last_error));
    if (part_value_find(part, "state", &value) && part_value_read(&value, &data) == OK)
        copy_value(answer->state, sizeof answer->state, value.row, &data);
    if (part_value_find(part, "last_error_time", &value) && part_value_read(&value, &data) == OK)
        copy_value(answer->last_error_time, sizeof answer->last_error_time, value.row, &data);
    answer->is_driver = part->is_driver;
    answer->failed = status.phase == PART_FAILED;
    answer->errors = counts.errors;
    answer->restarts = counts.restarts;
    return OK;
}

/* By name or, without one, by number. */
static bool find_value(Part *part, const IntrospectionRequest *request, PartValue *value)
{
    return request->name[0] ? part_value_find(part, request->name, value)
                            : part_value_at(part, request->number, value);
}

static const Action *find_action(Part *part, const IntrospectionRequest *request)
{
    return request->name[0] ? part_action_find(part, request->name)
                            : part_action_at(part, request->number);
}

static Error describe_value(Part *part, const IntrospectionRequest *request, void *to)
{
    IntrospectionValue *answer = to;
    PartValue value;
    ValueData data;

    if (!find_value(part, request, &value))
        return ERROR_NOT_FOUND;
    fill_field(&answer->field, value.row);
    answer->can_change = can_change(value.row);
    answer->normal = 1;
    if (value.row->type == VALUE_LIST)
        return OK;

    char limits[TEXT_FOR(answer->normal_limits)];
    value_normal_limits(value.row, limits, sizeof limits);
    COPY_TEXT(answer->normal_limits, limits);
    part_value_read(&value, &data); /* it can't fail: it isn't a list */
    copy_value(answer->text, sizeof answer->text, value.row, &data);
    answer->normal = value_normal(value.row, &data);
    return OK;
}

static Error describe_item(Part *part, const IntrospectionRequest *request, void *to)
{
    IntrospectionItem *answer = to;
    ValueData data[LENGTH(answer->fields)];
    PartValue list;
    uint32_t count = 0;

    if (!find_value(part, request, &list))
        return ERROR_NOT_FOUND;
    if (list.row->type != VALUE_LIST)
        return ERROR_BAD_REQUEST;
    switch (part_value_item(&list, request->item, data, LENGTH(data))) {
    case ITEM_OK: break;
    case ITEM_NONE: return ERROR_NOT_FOUND;
    case ITEM_TOO_MANY:
    case ITEM_DAMAGED: return ERROR_NOT_SUPPORTED;
    }

    const Value *rows = list.row->item;
    for (; count < LENGTH(data) && rows[count].type != VALUE_END; count++) {
        COPY_TEXT(answer->fields[count].name, rows[count].name);
        copy_value(answer->fields[count].text, sizeof answer->fields[count].text, &rows[count],
                   &data[count]);
    }
    answer->count = count;
    answer->more = rows[count].type != VALUE_END;
    return OK;
}

static Error describe_action(Part *part, const IntrospectionRequest *request, void *to)
{
    IntrospectionAction *answer = to;
    const Action *action = find_action(part, request);
    uint32_t count = 0;

    if (!action)
        return ERROR_NOT_FOUND;
    COPY_TEXT(answer->name, action->name);
    COPY_TEXT(answer->help, action->help);
    for (const Value *row = action->arguments; row && row->type != VALUE_END; row++)
        fill_field(&answer->arguments[count++], row);
    answer->arguments_count = count;
    return OK;
}

/* The error, and in the answer the reason. */
static Error refuse_change(IntrospectionText *answer, Error e, const char *name,
                           const char *reason)
{
    char text[TEXT_FOR(answer->text)];

    snprintf(text, sizeof text, "%s %s", name, reason);
    COPY_TEXT(answer->text, text);
    return e;
}

static Error change_value(Part *part, const IntrospectionRequest *request, void *to)
{
    IntrospectionText *answer = to;
    PartValue value;
    ValueData data;

    if (!find_value(part, request, &value))
        return ERROR_NOT_FOUND;

    const Value *row = value.row;
    if (!can_change(row))
        return refuse_change(answer, ERROR_NOT_SUPPORTED, row->name, "can't be set");
    if (request->texts_count != 1)
        return refuse_change(answer, ERROR_BAD_REQUEST, row->name, "needs exactly one text");
    if (value_from_text(row, request->texts[0], &data) != OK || !value_allowed(row, &data)) {
        static const char must_be[] = "must be ";
        char reason[TEXT_FOR(answer->text)];

        strcpy(reason, must_be);
        value_wanted(row, reason + strlen(must_be), sizeof reason - strlen(must_be));
        return refuse_change(answer, ERROR_BAD_REQUEST, row->name, reason);
    }

    Error e = part_value_change(&value, &data);
    if (e != OK) {
        COPY_TEXT(answer->text, error_text(e));
        return e;
    }
    part_value_read(&value, &data);
    copy_value(answer->text, sizeof answer->text, row, &data);
    return OK;
}

static Error run_action(Part *part, const IntrospectionRequest *request, void *to)
{
    IntrospectionText *answer = to;
    const Action *action = find_action(part, request);
    const char *arguments[ACTION_ARGUMENTS_MAX];
    char text[TEXT_FOR(answer->text)];

    if (!action)
        return ERROR_NOT_FOUND;
    for (uint32_t i = 0; i < request->texts_count; i++)
        arguments[i] = request->texts[i];
    Error e = part_action_run(part, action, arguments, request->texts_count, text, sizeof text);
    COPY_TEXT(answer->text, text);
    return e;
}

static const struct {
    size_t size, alignment; /* of the answer */
    Error (*run)(Part *, const IntrospectionRequest *, void *answer);
} operations[] = {
#define ANSWER(type) sizeof(type), _Alignof(type)
    [INTROSPECTION_PART] = { ANSWER(IntrospectionPart), describe_part },
    [INTROSPECTION_VALUE] = { ANSWER(IntrospectionValue), describe_value },
    [INTROSPECTION_ITEM] = { ANSWER(IntrospectionItem), describe_item },
    [INTROSPECTION_ACTION] = { ANSWER(IntrospectionAction), describe_action },
    [INTROSPECTION_CHANGE] = { ANSWER(IntrospectionText), change_value },
    [INTROSPECTION_RUN] = { ANSWER(IntrospectionText), run_action },
};

/* ---- The entrance ---- */

size_t introspect_answer_size(uint32_t operation)
{
    return operation < LENGTH(operations) ? operations[operation].size : 0;
}

static bool has_end(const char *text, size_t size)
{
    return memchr(text, '\0', size) != NULL;
}

static bool request_ok(const IntrospectionRequest *request)
{
    if (request->texts_count > LENGTH(request->texts) ||
        !has_end(request->part, sizeof request->part) ||
        !has_end(request->name, sizeof request->name))
        return false;
    for (size_t i = 0; i < LENGTH(request->texts); i++)
        if (!has_end(request->texts[i], sizeof request->texts[i]))
            return false;
    return true;
}

static Part *find_part(uint32_t operation, const IntrospectionRequest *request)
{
    if (request->part[0] || operation != INTROSPECTION_PART)
        return part_find(request->part);

    Part *part = part_next(NULL);
    for (uint32_t i = 0; part && i < request->number; i++)
        part = part_next(part);
    return part;
}

Error introspect(uint32_t version, uint32_t operation, const void *request, size_t request_size,
                 void *answer, size_t answer_size)
{
    IntrospectionRequest copy = { 0 }; /* another thread of the program may change the original */

    if (version != INTROSPECTION_VERSION)
        return ERROR_OTHER_VERSION; /* the size of the answer may be another too */
    if (request_size > 0 && request_size <= sizeof copy)
        memcpy(&copy, request, request_size);
    if (answer_size > 0)
        memset(answer, 0, answer_size);

    size_t size = introspect_answer_size(operation);
    if (size == 0 || answer_size != size ||
        (uintptr_t)answer % operations[operation].alignment != 0 ||
        request_size > sizeof copy || !request_ok(&copy))
        return ERROR_BAD_REQUEST;
    if (part_after_crash())
        return ERROR_NOT_SUPPORTED;

    Part *part = find_part(operation, &copy);
    return part ? operations[operation].run(part, &copy, answer) : ERROR_NOT_FOUND;
}
