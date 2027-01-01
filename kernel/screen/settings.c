/* /dev/screen/settings. Nothing in it is kept through restarts. */
#include <limits.h>
#include <string.h>

#include "resolver.h"
#include "screen/screen.h"
#include "screen/text.h"

static const struct {
    const char *key;
    bool *boolean;    /* or */
    unsigned *number;
    bool read_only;
} settings[] = {
    { "text_mode", .boolean = &screen_state.text_mode },
    { "text_columns", .number = &screen_state.columns, .read_only = true },
    { "text_rows", .number = &screen_state.rows, .read_only = true },
    { "text_cursor_column", .number = &screen_state.cursor_column },
    { "text_cursor_row", .number = &screen_state.cursor_row },
    { "text_cursor_visible", .boolean = &screen_state.cursor_visible },
};
#define SETTINGS (sizeof settings / sizeof settings[0])

/* SETTINGS: there is none with this key. */
static size_t find_setting(const char *key)
{
    size_t i = 0;

    while (i < SETTINGS && strcmp(settings[i].key, key) != 0)
        i++;
    return i;
}

static Error list_settings(Resource *resource, const char *inside, Names *names)
{
    Error e = OK;

    (void)resource;
    if (*inside)
        return find_setting(inside) < SETTINGS ? ERROR_WRONG_TYPE : ERROR_NOT_FOUND;
    for (size_t i = 0; i < SETTINGS && e == OK; i++)
        e = names_add(names, settings[i].key, NULL);
    return e;
}

static Error get_setting(Resource *resource, const char *key, DbValue *value)
{
    size_t i = find_setting(key);

    (void)resource;
    if (i == SETTINGS)
        return ERROR_NOT_FOUND;
    lock(&screen_lock);
    if (settings[i].boolean) {
        value->type = DB_BOOL;
        value->boolean = *settings[i].boolean;
    } else {
        value->type = DB_INT;
        value->integer = *settings[i].number;
    }
    unlock(&screen_lock);
    return OK;
}

static Error check_change(const DbChange *change)
{
    size_t i = find_setting(change->key);

    if (i == SETTINGS)
        return ERROR_NOT_FOUND;
    if (change->action != DB_SET || settings[i].read_only)
        return ERROR_NOT_SUPPORTED;
    return change->value.type == (settings[i].boolean ? DB_BOOL : DB_INT) ? OK : ERROR_BAD_REQUEST;
}

/* The nearest place. count 0: the size isn't known yet, and the module looks again when it is. */
static unsigned nearest(int64_t place, unsigned count)
{
    const int64_t most = count ? (int64_t)count - 1 : INT_MAX;

    return place < 0 ? 0 : (unsigned)(place > most ? most : place);
}

/* All but text_mode, which *text_mode gets. Whether the cursor has to be placed. With screen_lock. */
static bool take_changes(const DbChange *changes, const DbValue **text_mode)
{
    bool cursor = false;

    for (const DbChange *c = changes; c->action; c++) {
        const size_t i = find_setting(c->key);

        if (settings[i].boolean == &screen_state.text_mode) {
            *text_mode = &c->value;
            continue;
        }
        cursor = true;
        if (settings[i].boolean)
            *settings[i].boolean = c->value.boolean;
        else
            *settings[i].number = nearest(c->value.integer, settings[i].number == &screen_state.cursor_row
                                                                ? screen_state.rows
                                                                : screen_state.columns);
    }
    return cursor;
}

static Error update_settings(Resource *resource, const DbChange *changes)
{
    const DbValue *text_mode = NULL;
    bool shown = false;
    Error e = OK;

    (void)resource;
    for (const DbChange *c = changes; c->action && e == OK; c++)
        e = check_change(c);
    if (e != OK)
        return e;
    lock(&screen_lock);
    bool cursor = take_changes(changes, &text_mode);
    if (text_mode)
        e = screen_set_text_mode(text_mode->boolean, &shown);
    if (e == OK && cursor && !shown)
        e = text_show_cursor();
    unlock(&screen_lock);
    return e;
}

Resource screen_settings = { .type = RESOURCE_DATABASE, .list = list_settings, .get = get_setting,
                             .update = update_settings };

Error screen_change_text_mode(const ValueData *to)
{
    bool shown;

    lock(&screen_lock);
    Error e = screen_set_text_mode(to->boolean, &shown);
    unlock(&screen_lock);
    resolver_changed(&screen_settings, "text_mode"); /* the resolver doesn't see these changes */
    return e;
}
