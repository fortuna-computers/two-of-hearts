/* The commands on drivers and modules: "show", "set" and "do". All that is known about values and
 * actions is in kernel/part.h; here are only words and layout. */
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "internal.h"
#include "part.h"

/* ---- Finding ---- */

/* Drivers first. NULL after the last one. */
static Part *part_number(unsigned n)
{
    for (int drivers = 1; drivers >= 0; drivers--)
        for (Part *part = part_next(NULL); part; part = part_next(part))
            if (part->is_driver == drivers && n-- == 0)
                return part;
    return NULL;
}

/* The part of "sound" or "sound.volume", or NULL. *value: what comes after the ".", or NULL. */
static Part *find_part(const char *word, const char **value)
{
    size_t length = strcspn(word, ".");

    *value = word[length] ? word + length + 1 : NULL;
    for (Part *part = part_next(NULL); part; part = part_next(part))
        if (strlen(part->name) == length && memcmp(part->name, word, length) == 0)
            return part;
    return NULL;
}

/* The same. If there is none, says so. */
static Part *need_part(const char *word, const char **value)
{
    Part *part = find_part(word, value);

    if (!part)
        kshell_print(COLOR_ERROR, "%.*s: no such driver or module; show lists them\n",
                     (int)strcspn(word, "."), word);
    return part;
}

static bool need_value(Part *part, const char *name, PartValue *value)
{
    if (part_value_find(part, name, value))
        return true;
    kshell_print(COLOR_ERROR, "%s has no value \"%s\"; show %s lists them\n", part->name, name,
                 part->name);
    return false;
}

static bool can_change(const Value *row)
{
    return row->writable || row->change;
}

static void read_as_text(const PartValue *value, ValueData *data, char text[VALUE_TEXT_SIZE])
{
    part_value_read(value, data); /* it can't fail: no list comes here */
    value_to_text(value->row, data, text, VALUE_TEXT_SIZE);
}

/* ---- show: all the parts ---- */

static void show_part_line(Part *part, int name_width)
{
    PartStatus status;
    PartCounts counts;
    PartValue value;
    ValueData data;
    char text[VALUE_TEXT_SIZE] = "";

    part_status(part, &status);
    part_counts(part, &counts);
    if (part_value_find(part, "state", &value))
        read_as_text(&value, &data, text);
    /* A part that failed is all in red. */
    bool failed = status.phase == PART_FAILED;
    KshellColor state_color = status.phase == PART_WORKING ? COLOR_GOOD : COLOR_NORMAL;
    kshell_print(failed ? COLOR_ERROR : COLOR_NAME, "%-*s  ", name_width, part->name);
    kshell_print(failed ? COLOR_ERROR : state_color, "%-10s", text);
    kshell_print(failed ? COLOR_ERROR : counts.errors ? COLOR_WARNING : COLOR_NORMAL,
                 "  %5u error%-1s", counts.errors, counts.errors == 1 ? "" : "s");
    kshell_print(failed ? COLOR_ERROR : counts.restarts ? COLOR_WARNING : COLOR_NORMAL,
                 "  %5u restart%s", counts.restarts, counts.restarts == 1 ? "" : "s");
    if (failed && status.cause)
        kshell_print(COLOR_ERROR, "  why: %s failed", status.cause->name);
    else if (failed)
        kshell_print(COLOR_ERROR, "  why: %s", error_text(status.error));
    if (counts.errors > 0 && part_value_find(part, "last_error_time", &value)) {
        read_as_text(&value, &data, text);
        kshell_print(failed ? COLOR_ERROR : COLOR_WARNING, "  last: %s, %s",
                     error_text(counts.last_error), text);
    }
    kshell_print(failed ? COLOR_ERROR : COLOR_NORMAL, "\n");
}

static void show_parts(void)
{
    int width = 0;
    Part *part;

    for (part = part_next(NULL); part; part = part_next(part))
        if ((int)strlen(part->name) > width)
            width = (int)strlen(part->name);
    for (unsigned n = 0; (part = part_number(n)) != NULL; n++)
        show_part_line(part, width);
}

/* ---- show: one part ---- */

#define ITEM_FIELDS 16

/* Together, since only one command runs at a time, and it needs the text only after the item. */
static union {
    ValueData item[ITEM_FIELDS];
    char text[512];
} scratch;

static void show_item(const Value *fields, const ValueData *data)
{
    char text[VALUE_TEXT_SIZE];
    unsigned i;

    for (i = 0; i < ITEM_FIELDS && fields[i].type != VALUE_END; i++) {
        value_to_text(&fields[i], &data[i], text, sizeof text);
        kshell_print(COLOR_NORMAL, "%s%s %s", i == 0 ? "      " : ", ", fields[i].name, text);
    }
    kshell_print(COLOR_NORMAL, "%s\n", fields[i].type != VALUE_END ? ", ..." : "");
}

static void show_list(const PartValue *list, int name_width, int value_width)
{
    ValueData *data = scratch.item;
    const Value *row = list->row;
    char text[VALUE_TEXT_SIZE];
    ItemStatus status;
    unsigned count = 0;

    while ((status = part_value_item(list, count, data, 0)) == ITEM_OK)
        count++;
    snprintf(text, sizeof text, "%s%u item%s", status == ITEM_TOO_MANY ? "more than " : "", count,
             count == 1 ? "" : "s");
    kshell_print(COLOR_NORMAL, "  ");
    kshell_print(COLOR_NAME, "%-*s", name_width, row->name);
    if (row->help)
        kshell_print(COLOR_NORMAL, "  %-*s  %s\n", value_width, text, row->help);
    else
        kshell_print(COLOR_NORMAL, "  %s\n", text);
    for (unsigned i = 0; i < count; i++) {
        if (part_value_item(list, i, data, ITEM_FIELDS) != ITEM_OK)
            return; /* some went away meanwhile */
        show_item(row->item, data);
    }
    if (status == ITEM_TOO_MANY)
        kshell_print(COLOR_NORMAL, "      (it stops here, after %u)\n", count);
    if (status == ITEM_DAMAGED)
        kshell_print(COLOR_ERROR, "      the list is damaged after this\n");
}

/* "* volume  40  in percent". If the value isn't normal, also what would be. */
static void show_value(const PartValue *value, int name_width, int value_width)
{
    const Value *row = value->row;
    ValueData data;
    char text[VALUE_TEXT_SIZE], limits[VALUE_TEXT_SIZE] = "";

    if (row->type == VALUE_LIST) {
        show_list(value, name_width, value_width);
        return;
    }
    read_as_text(value, &data, text);
    bool normal = value_normal(row, &data);
    KshellColor color = normal ? COLOR_NORMAL : COLOR_ERROR;
    if (!normal)
        value_normal_limits(row, limits, sizeof limits);
    if (normal && !row->help)
        value_width = 0; /* nothing comes after it */
    kshell_print(color, "%c ", can_change(row) ? '*' : ' ');
    kshell_print(normal ? COLOR_NAME : color, "%-*s", name_width, row->name);
    kshell_print(color, "  %-*s", value_width, text);
    if (!normal)
        kshell_print(color, "  %s", limits);
    if (row->help)
        kshell_print(color, "%s %s", normal ? " " : ";", row->help);
    kshell_print(color, "\n");
}

/* Of the columns of names and of values. */
static void measure_values(Part *part, int *name_width, int *value_width)
{
    enum { MOST = 20 }; /* a longer text only moves its own help */
    PartValue value;
    ValueData data;
    char text[VALUE_TEXT_SIZE];

    *name_width = *value_width = 0;
    for (unsigned i = 0; part_value_at(part, i, &value); i++) {
        int length = (int)strlen(value.row->name);

        if (length > *name_width)
            *name_width = length;
        if (value.row->type == VALUE_LIST)
            continue;
        read_as_text(&value, &data, text);
        length = (int)strlen(text);
        if (length > *value_width)
            *value_width = length < MOST ? length : MOST;
    }
}

/* "  do audio tone FREQUENCY MILLISECONDS", one for each action. False if there are none. */
static bool show_actions(Part *part)
{
    char *text = scratch.text;
    const Action *action;

    for (unsigned n = 0; (action = part_action_at(part, n)) != NULL; n++) {
        kshell_print(COLOR_NORMAL, "  do %s ", part->name);
        kshell_print(COLOR_NAME, "%s", action->name);
        for (const Value *row = action->arguments; row && row->type != VALUE_END; row++) {
            snprintf(text, sizeof scratch.text, "%s", row->name);
            for (char *c = text; *c; c++)
                *c = (char)toupper((unsigned char)*c);
            kshell_print(COLOR_NORMAL, " %s", text);
        }
        kshell_print(COLOR_NORMAL, "%s%s\n", action->help ? "  " : "",
                     action->help ? action->help : "");
    }
    return part_action_at(part, 0) != NULL;
}

static void show_part(Part *part)
{
    PartValue value;
    int name_width, value_width;

    measure_values(part, &name_width, &value_width);
    for (unsigned i = 0; part_value_at(part, i, &value); i++)
        show_value(&value, name_width, value_width);
    if (part_action_at(part, 0))
        kshell_print(COLOR_NORMAL, "\n");
    show_actions(part);
}

/* One value, and what it can be. */
static void show_one_value(const PartValue *value)
{
    char *text = scratch.text;
    const Value *row = value->row;

    show_value(value, 0, 0);
    if (row->type == VALUE_LIST)
        return;
    if (can_change(row)) {
        value_wanted(row, text, sizeof scratch.text);
        kshell_print(COLOR_NORMAL, "  it can be set to %s\n", text);
    } else {
        kshell_print(COLOR_NORMAL, "  it can't be set\n");
    }
    value_normal_limits(row, text, sizeof scratch.text);
    if (text[0])
        kshell_print(COLOR_NORMAL, "  %s\n", text);
}

static void run_show(unsigned count, char **words)
{
    const char *name;
    PartValue value;

    if (count == 0) {
        show_parts();
        return;
    }
    Part *part = need_part(words[0], &name);
    if (!part)
        return;
    if (!name)
        show_part(part);
    else if (need_value(part, name, &value))
        show_one_value(&value);
}

/* ---- set and do ---- */

/* Why the part refused. */
static const char *reason(Part *part, Error e)
{
    PartStatus status;

    part_status(part, &status);
    if (e == ERROR_NOT_SUPPORTED && part_after_crash())
        return "not after a crash";
    if (e == ERROR_GONE && part->is_driver && status.phase != PART_WORKING)
        return "the driver isn't working";
    return error_text(e);
}

static void set_value(const PartValue *value, const char *new_text)
{
    char *text = scratch.text;
    const char *part = value->part->name, *name = value->row->name;
    ValueData data;

    if (!can_change(value->row)) {
        kshell_print(COLOR_ERROR, "%s.%s can't be set\n", part, name);
        return;
    }
    if (value_from_text(value->row, new_text, &data) != OK || !value_allowed(value->row, &data)) {
        value_wanted(value->row, text, sizeof scratch.text);
        kshell_print(COLOR_ERROR, "%s.%s must be %s\n", part, name, text);
        return;
    }
    Error e = part_value_change(value, &data);
    if (e != OK) {
        kshell_print(COLOR_ERROR, "%s.%s wasn't set: %s\n", part, name, reason(value->part, e));
        return;
    }
    read_as_text(value, &data, text);
    kshell_print(COLOR_NORMAL, "%s.%s is %s\n", part, name, text);
}

static void run_set(unsigned count, char **words)
{
    const char *name;
    PartValue value;

    if (strchr(words[0], '/')) {
        set_key(count, words);
        return;
    }
    Part *part = need_part(words[0], &name);
    if (!part) {
        kshell_print(COLOR_ERROR, "a path needs a /, such as ./%s\n", words[0]);
        return;
    }
    if (count > 2) {
        kshell_print(COLOR_ERROR, "a text with spaces goes between quotes\n");
        return;
    }
    if (!name)
        kshell_print(COLOR_ERROR, "which value of %s? show %s lists them\n", part->name,
                     part->name);
    else if (need_value(part, name, &value))
        set_value(&value, words[1]);
}

static void run_do(unsigned count, char **words)
{
    static char answer[256];
    const char *value;
    Part *part = need_part(words[0], &value);

    if (!part)
        return;
    if (value) {
        kshell_print(COLOR_ERROR, "an action goes after a space: do %s %s\n", part->name, value);
        return;
    }
    if (count == 1) {
        if (!show_actions(part))
            kshell_print(COLOR_NORMAL, "%s has no actions\n", part->name);
        return;
    }
    const Action *action = part_action_find(part, words[1]);
    if (!action) {
        kshell_print(COLOR_ERROR, "%s has no action \"%s\"; do %s lists them\n", part->name,
                     words[1], part->name);
        return;
    }
    Error e = part_action_run(part, action, (const char *const *)(words + 2), count - 2, answer,
                              sizeof answer);
    if (e == OK)
        kshell_print(COLOR_NORMAL, "%s\n", answer[0] ? answer : "ok");
    else if (answer[0])
        kshell_print(COLOR_ERROR, "%s: %s\n", reason(part, e), answer);
    else
        kshell_print(COLOR_ERROR, "%s\n", reason(part, e));
}

/* ---- Tab ---- */

static char candidate[LINE_BYTES + 1]; /* only the last one is kept */

/* Number n of the part's values, of all or of those that can be changed, as "PART.VALUE". */
static const char *complete_value(Part *part, bool to_change, unsigned n)
{
    PartValue value;

    for (unsigned i = 0; part_value_at(part, i, &value); i++)
        if ((!to_change || can_change(value.row)) && n-- == 0) {
            snprintf(candidate, sizeof candidate, "%s.%s", part->name, value.row->name);
            return candidate;
        }
    return NULL;
}

static const char *complete_part(unsigned n)
{
    Part *part = part_number(n);

    return part ? part->name : NULL;
}

/* "PART.", for those with something that can be changed. */
static const char *complete_part_to_change(unsigned n)
{
    Part *part;

    for (unsigned i = 0; (part = part_number(i)) != NULL; i++)
        if (complete_value(part, true, 0) && n-- == 0) {
            snprintf(candidate, sizeof candidate, "%s.", part->name);
            return candidate;
        }
    return NULL;
}

/* What the value may be, if it has names. */
static const char *complete_text(const Value *row, unsigned n)
{
    static const char *const yes_no[] = { "yes", "no", NULL };
    const char *const *names = row->type == VALUE_BOOL ? yes_no :
                               row->type == VALUE_NAMED ? row->names : NULL;

    return names ? names[n] : NULL;
}

static const char *complete_show(unsigned count, char **words, unsigned n)
{
    const char *name;
    Part *part = find_part(words[0], &name);

    if (count != 1)
        return NULL;
    if (!name)
        return complete_part(n);
    return part ? complete_value(part, false, n) : NULL;
}

static const char *complete_set(unsigned count, char **words, unsigned n)
{
    const char *name;
    Part *part = find_part(words[0], &name);
    PartValue value;

    if (strchr(words[0], '/'))
        return count == 1 ? complete_path(words[0], n) :
               count == 2 ? complete_key(words[0], words[1], n) : NULL;
    if (count == 1 && !name)
        return complete_part_to_change(n);
    if (!part || !name || count > 2)
        return NULL;
    if (count == 1)
        return complete_value(part, true, n);
    return part_value_find(part, name, &value) && can_change(value.row) ?
           complete_text(value.row, n) : NULL;
}

static const char *complete_do(unsigned count, char **words, unsigned n)
{
    const char *name;
    Part *part = find_part(words[0], &name);
    const Action *action;

    if (count == 1)
        return complete_part(n);
    if (!part || name)
        return NULL;
    if (count == 2) {
        action = part_action_at(part, n);
        return action ? action->name : NULL;
    }
    action = part_action_find(part, words[1]);
    const Value *row = action ? action->arguments : NULL;
    for (unsigned i = 3; row && i < count && row->type != VALUE_END; i++)
        row++;
    return row && row->type != VALUE_END ? complete_text(row, n) : NULL;
}

const KshellCommand parts_commands[] = {
    { "show", "[PART[.VALUE]]", "shows the drivers and modules, or one", true, run_show,
      complete_show },
    { "set", "PART.VALUE|PATH TEXT...", "changes a value of a driver, module or database", true,
      run_set, complete_set },
    { "do", "PART [ACTION] [WORD...]", "runs an action of a driver or module", true, run_do,
      complete_do },
    { 0 },
};
