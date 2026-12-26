/* The actions of the parts: their own tables, and those that every driver has. */
#include <string.h>

#include "driver.h"
#include "kernel.h"
#include "part_internal.h"

static Error restart(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)arguments;
    (void)answer;
    (void)size;
    return driver_restart((Driver *)part);
}

static const Action driver_actions[] = {
    { "restart", .run = restart, .help = "also one that has failed, and those that use it" },
    { 0 },
};

/* ---- Finding ---- */

static const Action *find_action(const Action *actions, const char *name)
{
    for (; actions && actions->name; actions++)
        if (strcmp(actions->name, name) == 0)
            return actions;
    return NULL;
}

const Action *part_action_at(Part *part, unsigned number)
{
    const Action *const tables[] = { part->actions, part->is_driver ? driver_actions : NULL };

    for (size_t i = 0; i < sizeof tables / sizeof tables[0]; i++)
        for (const Action *action = tables[i]; action && action->name; action++)
            if (number-- == 0)
                return action;
    return NULL;
}

const Action *part_action_find(Part *part, const char *name)
{
    const Action *own = find_action(part->actions, name);

    return own || !part->is_driver ? own : find_action(driver_actions, name);
}

/* ---- Checking a table ---- */

static unsigned count_arguments(const Action *action)
{
    unsigned count = 0;

    for (const Value *row = action->arguments; row && row->type != VALUE_END; row++)
        count++;
    return count;
}

static void check_arguments(const Part *part, const Action *action)
{
    if (count_arguments(action) > ACTION_ARGUMENTS_MAX)
        kernel_crash("part %s: action %s has more than %d arguments", part->name, action->name,
                     ACTION_ARGUMENTS_MAX);
    for (const Value *row = action->arguments; row && row->type != VALUE_END; row++) {
        const char *problem;

        if (!row->name || !row->name[0])
            kernel_crash("part %s: action %s: an argument has no name", part->name, action->name);
        if (part_find_row(action->arguments, row->name) != row)
            problem = "is there twice";
        else if (row->type == VALUE_LIST || row->type == VALUE_TIME)
            problem = "has a type that can't be made from text";
        else
            problem = part_row_problem(row);
        if (problem)
            kernel_crash("part %s: action %s: argument %s %s", part->name, action->name, row->name,
                         problem);
    }
}

void part_check_actions(const Part *part)
{
    for (const Action *action = part->actions; action && action->name; action++) {
        if (!action->name[0])
            kernel_crash("part %s: an action has no name", part->name);
        if (find_action(part->actions, action->name) != action)
            kernel_crash("part %s: two actions have the name %s", part->name, action->name);
        if (part->is_driver && find_action(driver_actions, action->name))
            kernel_crash("part %s: every driver has an action %s already", part->name,
                         action->name);
        if (!action->run)
            kernel_crash("part %s: action %s has no function", part->name, action->name);
        check_arguments(part, action);
    }
}

/* ---- Running ---- */

/* From text to data. If it can't, the answer says why. */
static Error read_arguments(const Action *action, const char *const arguments[], unsigned count,
                            ValueData *data, LongText *answer)
{
    unsigned needed = count_arguments(action);

    if (count != needed) {
        part_add_text(answer, "%s needs %u argument%s, not %u", action->name, needed,
                      needed == 1 ? "" : "s", count);
        for (unsigned i = 0; i < needed; i++)
            part_add_text(answer, "%s %s", i == 0 ? ":" : ",", action->arguments[i].name);
        return ERROR_BAD_REQUEST;
    }
    for (unsigned i = 0; i < count; i++) {
        const Value *row = &action->arguments[i];

        if (value_from_text(row, arguments[i], &data[i]) == OK && value_allowed(row, &data[i]))
            continue;
        char wanted[256];
        value_wanted(row, wanted, sizeof wanted);
        part_add_text(answer, "%s must be %s", row->name, wanted);
        return ERROR_BAD_REQUEST;
    }
    return OK;
}

/* A driver's own: it must be working, and can't stop in the middle. Not for driver_actions:
 * restart would wait for itself, and a failed driver couldn't be restarted. */
static bool needs_driver(const Part *part, const Action *action)
{
    return part->is_driver && !find_action(driver_actions, action->name);
}

Error part_action_run(Part *part, const Action *action, const char *const arguments[],
                      unsigned count, char *answer, size_t size)
{
    LongText text = { .text = answer, .size = size };
    ValueData data[ACTION_ARGUMENTS_MAX];
    Driver *driver = NULL;
    Error e;

    if (size > 0)
        answer[0] = '\0';
    if (part_after_crash() && !action->after_crash)
        return ERROR_NOT_SUPPORTED;
    e = read_arguments(action, arguments, count, data, &text);
    if (e != OK)
        return e;

    if (needs_driver(part, action) && !part_after_crash()) {
        driver = (Driver *)part;
        e = driver_begin(driver);
        if (e != OK)
            return e;
    }
    e = action->run(part, data, answer, size);
    if (driver)
        driver_end(driver);
    return e;
}
