/* The settings of the keyboards and mice, as two databases, and as they are kept in /settings/system. */
#include "settings.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "input/input-settings.h"
#include "input/input.h"
#include "log.h"
#include "resolver.h"

#define LAYOUTS "layouts" /* the list of what `layout` can be */

InputSettings input_settings;
static _Atomic(const KeyLayout *) layout; /* the same as input_settings.layout, to be read without the lock */
static bool can_save;                     /* the settings are ready. With input_lock */

typedef enum { LAYOUT, REPEAT_DELAY, REPEAT_RATE, MOUSE_SPEED, SETTINGS } SettingId;

static const struct {
    Resource *database;
    const char *key;      /* in it */
    const char *saved_as; /* in /settings/system */
    unsigned *number;     /* NULL: the layout, which is a text */
    unsigned min, max, first;
} settings[SETTINGS] = {
    [LAYOUT] = { &input_keyboard_settings, "layout", "input/layout", NULL, 0, 0, 0 }, /* first: see first_layout */
    [REPEAT_DELAY] = { &input_keyboard_settings, "repeat_delay", "input/repeat_delay",
                       &input_settings.repeat_delay, REPEAT_DELAY_MIN, REPEAT_DELAY_MAX, 500 },
    [REPEAT_RATE] = { &input_keyboard_settings, "repeat_rate", "input/repeat_rate",
                      &input_settings.repeat_rate, 0, REPEAT_RATE_MAX, 30 },
    [MOUSE_SPEED] = { &input_mouse_settings, "speed", "input/mouse_speed",
                      &input_settings.mouse_speed, MOUSE_SPEED_MIN, MOUSE_SPEED_MAX, 100 },
};

const KeyLayout *input_layout(void)
{
    return atomic_load(&layout);
}

/* Until the user chooses another. */
static const KeyLayout *first_layout(void)
{
    return layout_at(0); /* US */
}

/* ---- Changing. With input_lock ---- */

static unsigned in_range(SettingId id, int64_t number)
{
    return number < settings[id].min   ? settings[id].min
           : number > settings[id].max ? settings[id].max
                                       : (unsigned)number;
}

static void use_layout(const KeyLayout *chosen)
{
    memcpy(input_settings.layout, chosen->setting, sizeof input_settings.layout);
    atomic_store(&layout, chosen);
}

/* These two only leave the value to be saved later, by another thread. Under the lock, so that the last change is
 * also the last one saved. */
static void change_layout(const KeyLayout *chosen)
{
    use_layout(chosen);
    if (can_save)
        settings_save_text(settings[LAYOUT].saved_as, chosen->setting);
}

static void change_number(SettingId id, int64_t number)
{
    *settings[id].number = in_range(id, number);
    if (can_save)
        settings_save_int(settings[id].saved_as, *settings[id].number);
}

/* ---- The databases ---- */

/* SETTINGS: this database has none with this key. */
static SettingId find_setting(const Resource *database, const char *key)
{
    int id = 0;

    while (id < SETTINGS && (settings[id].database != database || strcmp(settings[id].key, key) != 0))
        id++;
    return (SettingId)id;
}

/* The layout of a key such as "layouts/3", or NULL. */
static const KeyLayout *layout_of_key(const char *key)
{
    const KeyLayout *l;
    char item[24];

    for (size_t i = 0; (l = layout_at(i)) != NULL; i++) {
        snprintf(item, sizeof item, LAYOUTS "/%zu", i);
        if (strcmp(item, key) == 0)
            return l;
    }
    return NULL;
}

/* The list or something in it. */
static bool is_of_layouts(const Resource *database, const char *key)
{
    return database == &input_keyboard_settings && (strcmp(key, LAYOUTS) == 0 || layout_of_key(key));
}

static Error list_layouts(Names *names)
{
    char position[24];
    Error e = OK;

    for (size_t i = 0; layout_at(i) && e == OK; i++) {
        snprintf(position, sizeof position, "%zu", i);
        e = names_add(names, position, NULL);
    }
    return e;
}

static Error list_settings(Resource *database, const char *inside, Names *names)
{
    Error e = OK;

    if (is_of_layouts(database, inside) && strcmp(inside, LAYOUTS) == 0)
        return list_layouts(names);
    if (*inside)
        return is_of_layouts(database, inside) || find_setting(database, inside) != SETTINGS
                   ? ERROR_WRONG_TYPE
                   : ERROR_NOT_FOUND;
    for (int id = 0; id < SETTINGS && e == OK; id++)
        if (settings[id].database == database)
            e = names_add(names, settings[id].key, NULL);
    return e == OK && database == &input_keyboard_settings ? names_add(names, LAYOUTS, NULL) : e;
}

static Error get_of_layouts(const char *key, DbValue *value)
{
    const KeyLayout *l = layout_of_key(key);

    value->type = l ? DB_TEXT : DB_LIST;
    return l ? db_value_set_text(value, l->setting) : OK;
}

static Error get_setting(Resource *database, const char *key, DbValue *value)
{
    SettingId id = find_setting(database, key);

    if (is_of_layouts(database, key))
        return get_of_layouts(key, value);
    if (id == SETTINGS)
        return ERROR_NOT_FOUND;
    if (id == LAYOUT) {
        value->type = DB_TEXT;
        return db_value_set_text(value, input_layout()->setting);
    }
    value->type = DB_INT;
    lock(&input_lock);
    value->integer = *settings[id].number;
    unlock(&input_lock);
    return OK;
}

static Error check_change(const Resource *database, const DbChange *change)
{
    SettingId id = find_setting(database, change->key);

    if (is_of_layouts(database, change->key))
        return ERROR_NOT_SUPPORTED;
    if (id == SETTINGS)
        return ERROR_NOT_FOUND;
    if (change->action != DB_SET)
        return ERROR_NOT_SUPPORTED;
    bool good = id == LAYOUT ? change->value.type == DB_TEXT && layout_find(change->value.text)
                             : change->value.type == DB_INT;
    return good ? OK : ERROR_BAD_REQUEST;
}

static Error update_settings(Resource *database, const DbChange *changes)
{
    for (const DbChange *c = changes; c->action; c++) {
        Error e = check_change(database, c);
        if (e != OK)
            return e;
    }
    lock(&input_lock);
    for (const DbChange *c = changes; c->action; c++) {
        SettingId id = find_setting(database, c->key);

        if (id == LAYOUT)
            change_layout(layout_find(c->value.text));
        else
            change_number(id, c->value.integer);
    }
    unlock(&input_lock);
    return OK;
}

#define DATABASE { .type = RESOURCE_DATABASE, .list = list_settings, .get = get_setting, .update = update_settings }
Resource input_keyboard_settings = DATABASE, input_mouse_settings = DATABASE;

/* ---- The part. The resolver doesn't see these changes, so who subscribed is told here ---- */

Error input_change_layout(const ValueData *to)
{
    const KeyLayout *chosen = layout_find(to->text);

    if (!chosen)
        return ERROR_BAD_REQUEST;
    lock(&input_lock);
    change_layout(chosen);
    unlock(&input_lock);
    resolver_changed(settings[LAYOUT].database, settings[LAYOUT].key);
    return OK;
}

static Error change_number_of_part(SettingId id, const ValueData *to)
{
    lock(&input_lock);
    change_number(id, (int64_t)to->unsigned_number); /* the part has checked its limits */
    unlock(&input_lock);
    resolver_changed(settings[id].database, settings[id].key);
    return OK;
}

Error input_change_repeat_delay(const ValueData *to)
{
    return change_number_of_part(REPEAT_DELAY, to);
}

Error input_change_repeat_rate(const ValueData *to)
{
    return change_number_of_part(REPEAT_RATE, to);
}

Error input_change_mouse_speed(const ValueData *to)
{
    return change_number_of_part(MOUSE_SPEED, to);
}

/* ---- The start ---- */

static const KeyLayout *read_layout(void)
{
    char setting[sizeof input_settings.layout];

    settings_text(settings[LAYOUT].saved_as, setting, sizeof setting, first_layout()->setting);
    const KeyLayout *found = layout_find(setting);
    if (!found)
        log_error("input", "%s ignored: there is no layout \"%s\"", settings[LAYOUT].saved_as, setting);
    return found ? found : first_layout();
}

static void settings_ready(void)
{
    unsigned numbers[SETTINGS];
    /* It may wait for the card, so not with the lock. */
    const KeyLayout *chosen = read_layout();

    for (int id = 0; id < SETTINGS; id++)
        if (settings[id].number)
            numbers[id] = in_range((SettingId)id, settings_int(settings[id].saved_as, settings[id].first));

    lock(&input_lock);
    use_layout(chosen);
    for (int id = 0; id < SETTINGS; id++)
        if (settings[id].number)
            *settings[id].number = numbers[id];
    can_save = true;
    unlock(&input_lock);
}

void input_settings_init(void)
{
    use_layout(first_layout());
    for (int id = 0; id < SETTINGS; id++)
        if (settings[id].number)
            *settings[id].number = settings[id].first;
    settings_register(settings_ready);
}
