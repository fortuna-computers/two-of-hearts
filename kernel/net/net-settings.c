#include "net/net-settings.h"

#include <stdio.h>
#include <string.h>

#include "log.h"
#include "net/internal.h"
#include "net/net-clock.h"
#include "resolver.h"
#include "settings.h"

#define FIRST_NAME "two-of-hearts"
#define FIRST_SERVER "pool.ntp.org"

NetSettings net_settings = { .name = FIRST_NAME, .set_clock = true, .clock_server = FIRST_SERVER };
static Lock changing; /* held during a whole change, with the driver's call. Before net_lock */

typedef enum { NAME, SET_CLOCK, CLOCK_SERVER, SETTINGS } SettingId;

static const struct {
    const char *key;      /* in the database */
    const char *saved_as; /* in /settings/system */
} settings[SETTINGS] = {
    [NAME] = { "name", "net/name" },
    [SET_CLOCK] = { "set_clock", "net/set_clock" },
    [CLOCK_SERVER] = { "clock_server", "net/clock_server" },
};

static bool is_server(const char *text)
{
    Destination to;

    return strlen(text) < sizeof net_settings.clock_server &&
           (destination_from_text(text, &to) || host_from_text(text, &to));
}

/* ---- Changing ---- */

/* The driver may take less than is right for a name, and then nothing is changed. With `changing`. */
static Error tell_driver(const char *name)
{
    Device *d;

    if (net_begin(&d) != OK)
        return OK; /* it is told when it comes */
    Error e = network_set_name(d, name);
    net_end(d);
    return e == ERROR_NOT_SUPPORTED ? OK : e;
}

static void save(SettingId id, const NetSettings *from)
{
    if (id == NAME)
        settings_save_text(settings[id].saved_as, from->name);
    else if (id == SET_CLOCK)
        settings_save_bool(settings[id].saved_as, from->set_clock);
    else
        settings_save_text(settings[id].saved_as, from->clock_server);
}

/* Of the right type, and right. Only puts it in `to`. */
static Error put_value(SettingId id, const DbValue *value, NetSettings *to)
{
    if (value->type != (id == SET_CLOCK ? DB_BOOL : DB_TEXT))
        return ERROR_BAD_REQUEST;
    if (id == SET_CLOCK) {
        to->set_clock = value->boolean;
        return OK;
    }
    if (!(id == NAME ? network_name_is_right(value->text) : is_server(value->text)))
        return ERROR_BAD_REQUEST;
    strcpy(id == NAME ? to->name : to->clock_server, value->text);
    return OK;
}

/* SETTINGS: there is none with this key. */
static SettingId find_setting(const char *key)
{
    int id = 0;

    while (id < SETTINGS && strcmp(settings[id].key, key) != 0)
        id++;
    return (SettingId)id;
}

static Error put_change(const DbChange *change, NetSettings *to)
{
    SettingId id = find_setting(change->key);

    if (id == SETTINGS)
        return ERROR_NOT_FOUND;
    return change->action == DB_SET ? put_value(id, &change->value, to) : ERROR_NOT_SUPPORTED;
}

/* The saves are handed over with `changing` held, so that the last change is also the last one saved. */
static Error change_settings(const DbChange *changes)
{
    Error e = OK;

    lock(&changing);
    NetSettings wanted = net_settings; /* it changes only under `changing` */
    for (const DbChange *c = changes; c->action && e == OK; c++)
        e = put_change(c, &wanted);
    if (e == OK && strcmp(wanted.name, net_settings.name) != 0)
        e = tell_driver(wanted.name);
    if (e == OK) {
        lock(&net_lock);
        if (wanted.set_clock &&
            (!net_settings.set_clock || strcmp(wanted.clock_server, net_settings.clock_server) != 0))
            net_clock_ask_soon();
        net_settings = wanted;
        bool can_save = net_can_save;
        unlock(&net_lock);
        for (const DbChange *c = changes; can_save && c->action; c++)
            save(find_setting(c->key), &wanted);
    }
    unlock(&changing);
    return e;
}

/* ---- The database ---- */

static Error list_settings(Resource *database, const char *inside, Names *names)
{
    Error e = OK;

    (void)database;
    if (*inside)
        return find_setting(inside) == SETTINGS ? ERROR_NOT_FOUND : ERROR_WRONG_TYPE;
    for (int id = 0; id < SETTINGS && e == OK; id++)
        e = names_add(names, settings[id].key, NULL);
    return e;
}

static Error get_setting(Resource *database, const char *key, DbValue *value)
{
    SettingId id = find_setting(key);
    Error e = OK;

    (void)database;
    if (id == SETTINGS)
        return ERROR_NOT_FOUND;
    value->type = id == SET_CLOCK ? DB_BOOL : DB_TEXT;
    lock(&net_lock);
    if (id == SET_CLOCK)
        value->boolean = net_settings.set_clock;
    else
        e = db_value_set_text(value, id == NAME ? net_settings.name : net_settings.clock_server);
    unlock(&net_lock);
    return e;
}

static Error update_settings(Resource *database, const DbChange *changes)
{
    (void)database;
    return change_settings(changes);
}

Resource net_settings_database = {
    .type = RESOURCE_DATABASE, .list = list_settings, .get = get_setting, .update = update_settings,
};

/* ---- The part. The resolver doesn't see these changes, so who subscribed is told here ---- */

static Error change_by_part(SettingId id, DbValue value)
{
    Error e = change_settings((DbChange[]){ { .action = DB_SET, .key = settings[id].key, .value = value }, { 0 } });

    if (e == OK)
        resolver_changed(&net_settings_database, settings[id].key);
    return e;
}

Error net_change_name(const ValueData *to)
{
    return change_by_part(NAME, (DbValue){ .type = DB_TEXT, .text = (char *)to->text });
}

Error net_change_set_clock(const ValueData *to)
{
    return change_by_part(SET_CLOCK, (DbValue){ .type = DB_BOOL, .boolean = to->boolean });
}

Error net_change_clock_server(const ValueData *to)
{
    return change_by_part(CLOCK_SERVER, (DbValue){ .type = DB_TEXT, .text = (char *)to->text });
}

/* ---- The start, and a new driver ---- */

static void log_ignored(SettingId id, const char *text)
{
    log_error("net", "%s ignored: \"%s\" isn't right", settings[id].saved_as, text);
}

void net_settings_read(void)
{
    NetSettings read;

    settings_text(settings[NAME].saved_as, read.name, sizeof read.name, FIRST_NAME);
    read.set_clock = settings_bool(settings[SET_CLOCK].saved_as, true);
    settings_text(settings[CLOCK_SERVER].saved_as, read.clock_server, sizeof read.clock_server, FIRST_SERVER);
    if (!network_name_is_right(read.name)) {
        log_ignored(NAME, read.name);
        strcpy(read.name, FIRST_NAME);
    }
    if (!is_server(read.clock_server)) {
        log_ignored(CLOCK_SERVER, read.clock_server);
        strcpy(read.clock_server, FIRST_SERVER);
    }
    lock(&changing);
    lock(&net_lock);
    net_settings = read;
    unlock(&net_lock);
    unlock(&changing);
}

void net_settings_give(void)
{
    lock(&changing);
    Error e = tell_driver(net_settings.name);
    if (e != OK)
        log_error("net", "the network doesn't take the name %s: %s", net_settings.name, error_text(e));
    unlock(&changing);
}

void net_settings_init(void)
{
    lock_init(&changing);
}
