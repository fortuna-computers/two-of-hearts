#include <string.h>

#include "log.h"
#include "monocypher.h"
#include "net/internal.h"
#include "net/wifi.h"
#include "resolver.h"
#include "resolver/db-key.h"

#define KNOWN_MAX 32
#define FAILED_MAX 8 /* that never worked */

const NetworkInterface wifi_automatic = { .name = WIFI_INTERFACE, .automatic = true };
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
    wifi_saved_let_go(k);
}

static KnownNetwork *add_known(const char *name)
{
    KnownNetwork *k = mem_alloc(sizeof *k), **last = &known_networks;

    if (!k)
        return NULL;
    *k = (KnownNetwork){ .state = KNOWN_JOINING, .interface = wifi_automatic };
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

void known_set_saved(KnownNetwork *k, bool saved)
{
    bool same = k->saved == saved;

    k->saved = saved;
    if (!same)
        tell(k);
}

void known_save(KnownNetwork *k)
{
    known_set_saved(k, false);
    k->to_save = true;
}

static unsigned count_known(void)
{
    unsigned count = 0;

    for (const KnownNetwork *k = known_networks; k; k = k->next)
        count += !k->removed;
    return count;
}

Error known_add_saved(const KnownNetwork *read)
{
    KnownNetwork *k = known_find(read->name);

    if (k) {
        k->in_file = true;
        return OK;
    }
    k = count_known() < KNOWN_MAX ? add_known(read->name) : NULL;
    if (!k)
        return ERROR_NO_MEMORY;
    strcpy(k->password, read->password);
    k->interface = read->interface;
    k->worked = k->saved = k->in_file = true;
    k->state = KNOWN_AWAY;
    tell(k);
    return OK;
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

static bool is_wanted(const Wanted *wanted, const char *name)
{
    return wanted->any && strcmp(wanted->name, name) == 0;
}

/* The network itself, or its password. */
static Error read_join(const DbValue *value, const char *name, bool password, Wanted *wanted)
{
    if (password ? value->type != DB_TEXT || strlen(value->text) >= WIFI_PASSWORD_SIZE : value->type != DB_OBJECT)
        return ERROR_BAD_REQUEST;
    if (wanted->any && !is_wanted(wanted, name))
        return ERROR_BAD_REQUEST; /* one at a time */
    wanted->any = true;
    strcpy(wanted->name, name);
    strcpy(wanted->password, password ? value->text : "");
    return OK;
}

/* Only marks what is removed, and puts in `wanted` what is joined. The addresses are for read_addresses. */
static Error read_change(const DbChange *change, Wanted *wanted)
{
    const char *field = change->key;
    char name[WIFI_NAME_SIZE];

    if (change->action != DB_SET && change->action != DB_REMOVE)
        return ERROR_NOT_SUPPORTED;
    if (db_key_next(&field, name, sizeof name) != OK || !wifi_name_is_right(name))
        return ERROR_BAD_REQUEST;
    KnownNetwork *k = known_find(name);
    bool is_there = (k && !k->removed) || is_wanted(wanted, name);
    bool removes = change->action == DB_REMOVE, address = field && address_is_key(field);
    if (field && !address && (removes || strcmp(field, "password") != 0))
        return ERROR_BAD_REQUEST;
    if ((field || removes) && !is_there)
        return ERROR_NOT_FOUND;
    if (address)
        return OK;
    if (!removes)
        return read_join(&change->value, name, field != NULL, wanted);
    if (is_wanted(wanted, name))
        wanted->any = false;
    if (k)
        k->removed = true;
    return OK;
}

/* What all the changes make of the interface of one network. */
static Error read_addresses(const DbChange *changes, const char *name, const NetworkInterface *present,
                            NetworkInterface *to)
{
    AddressTexts texts;
    bool any_set = false;
    Error e = OK;

    address_texts_show(present, &texts);
    for (const DbChange *c = changes; c->action && e == OK; c++) {
        const char *field = c->key;
        char changed[WIFI_NAME_SIZE];

        db_key_next(&field, changed, sizeof changed);
        if (strcmp(changed, name) != 0 || (field && !address_is_key(field)))
            continue;
        if (c->action == DB_REMOVE) {
            address_texts_remove(&texts, field ? field : "address"); /* a removed network may be back */
            any_set &= field != NULL;
        } else if (field) {
            e = address_texts_put(&texts, field, &c->value);
            any_set = true;
        }
    }
    if (e != OK)
        return e;
    if (*texts.address)
        return address_texts_read(&texts, WIFI_INTERFACE, to) ? ERROR_BAD_REQUEST : OK;
    *to = wifi_automatic;
    return any_set ? ERROR_BAD_REQUEST : OK; /* the others need an address */
}

static Error check_addresses(const DbChange *changes, const Wanted *wanted)
{
    NetworkInterface ignored;
    const KnownNetwork *same = wanted->any ? known_find(wanted->name) : NULL;
    Error e = OK;

    if (wanted->any && (!same || same->removed))
        e = read_addresses(changes, wanted->name, &wifi_automatic, &ignored);
    for (const KnownNetwork *k = known_networks; k && e == OK; k = k->next)
        if (!k->removed)
            e = read_addresses(changes, k->name, &k->interface, &ignored);
    return e;
}

static Error check_wanted(const Wanted *wanted)
{
    const KnownNetwork *present = known_find(wanted->name);
    Error e = net_wifi_can_join();

    if (e != OK || (present && !present->removed))
        return e;
    return count_known() < KNOWN_MAX ? OK : ERROR_NO_MEMORY;
}

static bool same_interface(const NetworkInterface *a, const NetworkInterface *b)
{
    enum { BYTES = sizeof a->address.bytes };

    return a->automatic == b->automatic && a->prefix == b->prefix &&
           memcmp(a->address.bytes, b->address.bytes, BYTES) == 0 &&
           memcmp(a->gateway.bytes, b->gateway.bytes, BYTES) == 0 &&
           memcmp(a->name_server.bytes, b->name_server.bytes, BYTES) == 0;
}

/* They were checked already. */
static void change_addresses(const DbChange *changes)
{
    NetworkInterface interface;

    for (KnownNetwork *k = known_networks; k; k = k->next) {
        if (read_addresses(changes, k->name, &k->interface, &interface) != OK ||
            same_interface(&k->interface, &interface))
            continue;
        k->interface = interface;
        if (k->worked)
            known_save(k);
        net_wifi_address_changed(k);
        tell(k); /* `address` takes the others with it */
    }
}

static Error make_changes(const DbChange *changes, const Wanted *wanted)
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
    change_addresses(changes);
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
        e = check_addresses(changes, &wanted);
    if (e == OK)
        e = make_changes(changes, &wanted);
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
    AddressTexts texts;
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
    if (k) {
        *seen = (Seen){ .state = k->state, .error = k->error, .saved = k->saved };
        address_texts_show(&k->interface, &seen->texts);
    }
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
    if (address_is_key(field))
        return address_texts_get(&seen.texts, field, value);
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
    for (const char *const *key = address_keys; *key && e == OK; key++) {
        value = (DbValue){ 0 }; /* no room for a text: only whether it is there */
        if (address_texts_get(&seen.texts, *key, &value) != ERROR_NOT_FOUND)
            e = names_add(names, *key, NULL);
    }
    return e;
}

Resource wifi_known_database = {
    .type = RESOURCE_DATABASE, .list = list_known, .get = get_value, .update = update_known,
};
