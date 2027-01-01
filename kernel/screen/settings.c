/* /dev/screen/settings. Nothing in it is kept through restarts. */
#include <limits.h>
#include <string.h>

#include "resolver.h"
#include "screen/mode.h"
#include "screen/screen.h"
#include "screen/text.h"

static unsigned colors = 256; /* of every mode that the module uses */

static const struct {
    const char *key;
    bool *boolean;    /* or */
    unsigned *number;
    bool read_only;
} settings[] = {
    { "width", .number = &screen_state.width },
    { "height", .number = &screen_state.height },
    { "pictures", .number = &screen_state.pictures },
    { "colors", .number = &colors, .read_only = true },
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
    if (mode_has_key(inside))
        return mode_list_keys(inside, names);
    if (*inside)
        return find_setting(inside) < SETTINGS ? ERROR_WRONG_TYPE : ERROR_NOT_FOUND;
    for (size_t i = 0; i < SETTINGS && e == OK; i++)
        e = names_add(names, settings[i].key, NULL);
    return e == OK ? names_add(names, MODES_KEY, NULL) : e;
}

static Error get_setting(Resource *resource, const char *key, DbValue *value)
{
    size_t i = find_setting(key);

    (void)resource;
    if (mode_has_key(key))
        return mode_get(key, value);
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

    if (mode_has_key(change->key))
        return ERROR_NOT_SUPPORTED;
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

/* Is this one of those that change the mode, all together? */
static bool is_of_mode(size_t setting)
{
    const unsigned *number = settings[setting].number;

    return number == &screen_state.width || number == &screen_state.height || number == &screen_state.pictures;
}

/* The size, with the number of pictures, comes before all the rest, since it can be refused, and the place of the cursor
 * depends on it. *changed as in screen_set_size. With screen_lock. */
static Error take_size(const DbChange *changes, bool *changed)
{
    int64_t width = screen_state.width, height = screen_state.height;
    unsigned pictures = 0;

    for (const DbChange *c = changes; c->action; c++) {
        const size_t i = find_setting(c->key);

        if (settings[i].number == &screen_state.width)
            width = c->value.integer;
        else if (settings[i].number == &screen_state.height)
            height = c->value.integer;
        else if (settings[i].number == &screen_state.pictures) {
            if (c->value.integer != 1 && c->value.integer != 2)
                return ERROR_BAD_REQUEST;
            pictures = (unsigned)c->value.integer;
        }
    }
    return screen_set_size(width, height, pictures, changed);
}

/* All but the size, and text_mode, which *text_mode gets. Whether the cursor has to be placed. With screen_lock. */
static bool take_changes(const DbChange *changes, const DbValue **text_mode)
{
    bool cursor = false;

    for (const DbChange *c = changes; c->action; c++) {
        const size_t i = find_setting(c->key);

        if (settings[i].boolean == &screen_state.text_mode) {
            *text_mode = &c->value;
            continue;
        }
        if (is_of_mode(i))
            continue;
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
    bool shown = false, new_size = false;
    Error e = OK;

    (void)resource;
    for (const DbChange *c = changes; c->action && e == OK; c++)
        e = check_change(c);
    if (e != OK)
        return e;
    lock(&screen_lock);
    const Error size_error = take_size(changes, &new_size);
    if (size_error != OK && !new_size) {
        unlock(&screen_lock);
        return size_error;
    }
    bool cursor = take_changes(changes, &text_mode);
    if (text_mode)
        e = screen_set_text_mode(text_mode->boolean, &shown);
    if (e == OK && cursor && !shown)
        e = text_show_cursor();
    unlock(&screen_lock);
    return e == OK ? size_error : e;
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
