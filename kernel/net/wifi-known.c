#include <string.h>

#include "log.h"
#include "monocypher.h"
#include "net/internal.h"
#include "net/wifi.h"
#include "resolver.h"
#include "resolver/db-key.h"

#define KNOWN_MAX 32
#define FAILED_MAX 8 /* that never worked */

KnownNetwork *known_networks; /* in the order in which they were added */

static const char *const state_names[] = { "joining", "connected", "away", "failed", NULL };

const Value known_values[] = {
    { "name", VALUE_TEXT, .offset = offsetof(KnownNetwork, name) },
    { "state", VALUE_NAMED, .offset = offsetof(KnownNetwork, state), .names = state_names },
    { "saved", VALUE_BOOL, .offset = offsetof(KnownNetwork, saved) },
    { 0 },
};

/* ---- The list. With net_lock ---- */

KnownNetwork *known_find(const char *name)
{
    KnownNetwork *k = known_networks;

    while (k && strcmp(k->name, name) != 0)
        k = k->next;
    return k;
}

/* Without telling who subscribed. */
static void remove_known(KnownNetwork *k)
{
    KnownNetwork **link = &known_networks;

    while (*link != k)
        link = &(*link)->next;
    *link = k->next;
    net_wifi_forget(k);
    crypto_wipe(k, sizeof *k); /* the passwords */
    mem_free(k);
}

static KnownNetwork *add_known(const char *name)
{
    KnownNetwork *k = mem_alloc(sizeof *k), **last = &known_networks;

    if (!k)
        return NULL;
    *k = (KnownNetwork){ .state = KNOWN_JOINING };
    strcpy(k->name, name);
    while (*last)
        last = &(*last)->next;
    *last = k;
    return k;
}

static void tell(const KnownNetwork *k)
{
    char key[WIFI_KEY_SIZE];

    resolver_changed(&wifi_known_database, wifi_key(k->name, key));
}

void known_set_state(KnownNetwork *k, KnownState state, Error error)
{
    static unsigned failures;
    bool same = k->state == state && (state != KNOWN_FAILED || k->error == error);

    k->state = state;
    k->error = error;
    if (state == KNOWN_FAILED)
        k->failed_number = ++failures;
    if (!same)
        tell(k);
}

void known_limit_failed(void)
{
    KnownNetwork *oldest = NULL;
    unsigned count = 0;

    for (KnownNetwork *k = known_networks; k; k = k->next) {
        if (k->worked || k->state != KNOWN_FAILED)
            continue;
        count++;
        if (!oldest || k->failed_number < oldest->failed_number)
            oldest = k;
    }
    if (count > FAILED_MAX) {
        tell(oldest);
        remove_known(oldest);
    }
}

/* ---- Changing. With net_lock ---- */

/* The one network that an update wants to join, new or with another password. */
typedef struct {
    bool any;
    char name[WIFI_NAME_SIZE];
    char password[WIFI_PASSWORD_SIZE];
} Wanted;

static Error read_set(const DbValue *value, const char *name, const char *field, bool exists, Wanted *wanted)
{
    bool same = wanted->any && strcmp(wanted->name, name) == 0;

    if (field ? strcmp(field, "password") != 0 || value->type != DB_TEXT || strlen(value->text) >= WIFI_PASSWORD_SIZE
              : value->type != DB_OBJECT)
        return ERROR_BAD_REQUEST;
    if (wanted->any && !same)
        return ERROR_BAD_REQUEST; /* one at a time */
    if (field && !same && !exists)
        return ERROR_NOT_FOUND;
    wanted->any = true;
    strcpy(wanted->name, name);
    strcpy(wanted->password, field ? value->text : "");
    return OK;
}

/* Only marks what is removed, and puts in `wanted` what is set. */
static Error read_change(const DbChange *change, Wanted *wanted)
{
    const char *field = change->key;
    char name[WIFI_NAME_SIZE];

    if (change->action != DB_SET && change->action != DB_REMOVE)
        return ERROR_NOT_SUPPORTED;
    if (db_key_next(&field, name, sizeof name) != OK || !wifi_name_is_right(name))
        return ERROR_BAD_REQUEST;
    KnownNetwork *k = known_find(name);
    bool exists = k && !k->removed;
    if (change->action == DB_SET)
        return read_set(&change->value, name, field, exists, wanted);
    if (field)
        return ERROR_BAD_REQUEST;
    bool was_wanted = wanted->any && strcmp(wanted->name, name) == 0;
    if (!exists && !was_wanted)
        return ERROR_NOT_FOUND;
    if (was_wanted)
        wanted->any = false;
    if (k)
        k->removed = true;
    return OK;
}

static Error check_wanted(const Wanted *wanted)
{
    const KnownNetwork *present = known_find(wanted->name);
    unsigned count = 0;
    Error e = net_wifi_can_join();

    if (e != OK || (present && !present->removed))
        return e;
    for (const KnownNetwork *k = known_networks; k; k = k->next)
        count += !k->removed;
    return count < KNOWN_MAX ? OK : ERROR_NO_MEMORY;
}

static Error make_changes(const Wanted *wanted)
{
    KnownNetwork *k = NULL;

    if (wanted->any) {
        k = known_find(wanted->name);
        if (!k || k->removed)
            k = add_known(wanted->name); /* before the removals, which can't be taken back */
        if (!k)
            return ERROR_NO_MEMORY;
    }
    for (KnownNetwork *now = known_networks, *next; now; now = next) {
        next = now->next;
        if (now->removed)
            remove_known(now);
    }
    if (k) {
        strcpy(k->new_password, wanted->password);
        net_wifi_join_first(k);
    }
    return OK;
}

static Error update_known(Resource *database, const DbChange *changes)
{
    Wanted wanted = { 0 };
    Error e = OK;

    (void)database;
    lock(&net_lock);
    for (KnownNetwork *k = known_networks; k; k = k->next)
        k->removed = false;
    for (const DbChange *c = changes; c->action && e == OK; c++)
        e = read_change(c, &wanted);
    if (e == OK && wanted.any)
        e = check_wanted(&wanted);
    if (e == OK)
        e = make_changes(&wanted);
    net_wifi_wake();
    unlock(&net_lock);
    crypto_wipe(&wanted, sizeof wanted);
    return e;
}

/* ---- The database ---- */

/* What can be seen of one. */
typedef struct {
    KnownState state;
    Error error;
    bool saved;
} Seen;

/* *field: what comes after its name in the key, or NULL. */
static Error find_seen(const char *key, Seen *seen, const char **field)
{
    char name[WIFI_NAME_SIZE];

    if (!*key || db_key_next(&key, name, sizeof name) != OK)
        return ERROR_NOT_FOUND;
    *field = key;
    lock(&net_lock);
    const KnownNetwork *k = known_find(name);
    if (k)
        *seen = (Seen){ .state = k->state, .error = k->error, .saved = k->saved };
    unlock(&net_lock);
    return k ? OK : ERROR_NOT_FOUND;
}

/* Of the network that is connected. It may have been lost just now. */
static Error get_signal(DbValue *value)
{
    int signal;

    if (net_wifi_signal(&signal) != OK)
        return ERROR_NOT_FOUND;
    value->type = DB_INT;
    value->integer = signal;
    return OK;
}

/* The password is as if it weren't there. */
static Error get_value(Resource *database, const char *key, DbValue *value)
{
    const char *field;
    Seen seen;
    Error e = find_seen(key, &seen, &field);

    (void)database;
    if (e != OK)
        return e;
    if (!field) {
        value->type = DB_OBJECT;
        return OK;
    }
    if (strcmp(field, "signal") == 0 && seen.state == KNOWN_CONNECTED)
        return get_signal(value);
    if (strcmp(field, "saved") == 0) {
        value->type = DB_BOOL;
        value->boolean = seen.saved;
        return OK;
    }
    value->type = DB_TEXT;
    if (strcmp(field, "state") == 0)
        return db_value_set_text(value, state_names[seen.state]);
    if (strcmp(field, "error") == 0 && seen.state == KNOWN_FAILED)
        return db_value_set_text(value, error_text(seen.error));
    return ERROR_NOT_FOUND;
}

/* The names are copied first, so that net_lock isn't held while they are given. */
static Error list_names(Names *names)
{
    char (*list)[WIFI_NAME_SIZE] = mem_alloc(KNOWN_MAX * sizeof *list);
    unsigned count = 0;
    Error e = OK;

    if (!list)
        return ERROR_NO_MEMORY;
    lock(&net_lock);
    for (const KnownNetwork *k = known_networks; k && count < KNOWN_MAX; k = k->next)
        strcpy(list[count++], k->name);
    unlock(&net_lock);
    for (unsigned i = 0; i < count && e == OK; i++)
        e = names_add(names, list[i], NULL);
    mem_free(list);
    return e;
}

static Error list_known(Resource *database, const char *inside, Names *names)
{
    const char *field;
    Seen seen;
    DbValue value = { 0 };

    if (!*inside)
        return list_names(names);
    Error e = find_seen(inside, &seen, &field);
    if (e != OK)
        return e;
    if (field) {
        e = get_value(database, inside, &value);
        return e == OK || e == ERROR_BAD_REQUEST ? ERROR_WRONG_TYPE : e; /* a text has no room here */
    }
    e = names_add(names, "state", NULL);
    if (e == OK && seen.state == KNOWN_FAILED)
        e = names_add(names, "error", NULL);
    if (e == OK)
        e = names_add(names, "saved", NULL);
    if (e == OK && seen.state == KNOWN_CONNECTED)
        e = names_add(names, "signal", NULL);
    return e;
}

Resource wifi_known_database = {
    .type = RESOURCE_DATABASE, .list = list_known, .get = get_value, .update = update_known,
};
