#include <string.h>

#include "log.h"
#include "net/internal.h"
#include "net/wifi.h"
#include "resolver.h"
#include "settings.h"

WifiSettings wifi_settings = { .on = true };

typedef enum { ON, COUNTRY, SETTINGS } SettingId;

static const struct {
    const char *key;      /* in the database */
    const char *saved_as; /* in /settings/system */
} settings[SETTINGS] = {
    [ON] = { "on", "net/wifi_on" },
    [COUNTRY] = { "country", "net/wifi_country" },
};

/* SETTINGS: there is none with this key. */
static SettingId find_setting(const char *key)
{
    int id = 0;

    while (id < SETTINGS && strcmp(settings[id].key, key) != 0)
        id++;
    return (SettingId)id;
}

static bool is_capital(char c)
{
    return c >= 'A' && c <= 'Z';
}

static bool country_is_right(const char *text)
{
    return !*text || (is_capital(text[0]) && is_capital(text[1]) && !text[2]);
}

/* ---- Changing ---- */

static Error put_change(const DbChange *change, WifiSettings *to)
{
    SettingId id = find_setting(change->key);
    const DbValue *value = &change->value;

    if (id == SETTINGS)
        return ERROR_NOT_FOUND;
    if (change->action != DB_SET)
        return ERROR_NOT_SUPPORTED;
    if (value->type != (id == ON ? DB_BOOL : DB_TEXT))
        return ERROR_BAD_REQUEST;
    if (id == ON) {
        to->on = value->boolean;
        return OK;
    }
    if (!country_is_right(value->text))
        return ERROR_BAD_REQUEST;
    strcpy(to->country, value->text);
    return OK;
}

/* The thread gives them to the driver. They are handed over to be saved with net_lock held, so that the last
 * change is also the last one saved. */
static Error change_settings(const DbChange *changes)
{
    Error e = OK;

    lock(&net_lock);
    WifiSettings wanted = wifi_settings;
    for (const DbChange *c = changes; c->action && e == OK; c++)
        e = put_change(c, &wanted);
    if (e == OK) {
        wifi_settings = wanted;
        for (const DbChange *c = changes; net_can_save && c->action; c++) {
            if (find_setting(c->key) == ON)
                settings_save_bool(settings[ON].saved_as, wanted.on);
            else
                settings_save_text(settings[COUNTRY].saved_as, wanted.country);
        }
        net_wifi_wake();
    }
    unlock(&net_lock);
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
    value->type = id == ON ? DB_BOOL : DB_TEXT;
    lock(&net_lock);
    if (id == ON)
        value->boolean = wifi_settings.on;
    else
        e = db_value_set_text(value, wifi_settings.country);
    unlock(&net_lock);
    return e;
}

static Error update_settings(Resource *database, const DbChange *changes)
{
    (void)database;
    return change_settings(changes);
}

Resource wifi_settings_database = {
    .type = RESOURCE_DATABASE, .list = list_settings, .get = get_setting, .update = update_settings,
};

/* ---- The part. The resolver doesn't see these changes, so who subscribed is told here ---- */

static Error change_by_part(SettingId id, DbValue value)
{
    Error e = change_settings((DbChange[]){ { .action = DB_SET, .key = settings[id].key, .value = value }, { 0 } });

    if (e == OK)
        resolver_changed(&wifi_settings_database, settings[id].key);
    return e;
}

Error wifi_change_on(const ValueData *to)
{
    return change_by_part(ON, (DbValue){ .type = DB_BOOL, .boolean = to->boolean });
}

Error wifi_change_country(const ValueData *to)
{
    return change_by_part(COUNTRY, (DbValue){ .type = DB_TEXT, .text = (char *)to->text });
}

/* ---- The start ---- */

void wifi_settings_read(void)
{
    WifiSettings read;
    char country[8]; /* longer than is right, so that a longer one is seen */

    read.on = settings_bool(settings[ON].saved_as, true);
    settings_text(settings[COUNTRY].saved_as, country, sizeof country, "");
    if (!country_is_right(country)) {
        log_error("net", "%s ignored: \"%s\" isn't two capital letters", settings[COUNTRY].saved_as, country);
        country[0] = '\0';
    }
    strcpy(read.country, country);
    lock(&net_lock);
    wifi_settings = read;
    unlock(&net_lock);
}
