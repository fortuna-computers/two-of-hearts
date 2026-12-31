#include "net/interfaces.h"

#include <string.h>

#include "log.h"
#include "net/internal.h"
#include "net/net-clock.h"
#include "resolver.h"
#include "settings.h"

#define ETHERNET "ethernet" /* the only one that can be changed here */

#define SAVED "net/ethernet_" /* and the key */
#define SAVED_ADDRESS SAVED "address" /* "": automatic, and then the others don't count */
#define SAVED_PREFIX SAVED "prefix"
#define SAVED_GATEWAY SAVED "gateway"
#define SAVED_NAME_SERVER SAVED "name_server"

Interface *interfaces;
static Lock changing; /* held while the driver is asked or told, so that what was last seen is the newest. Before net_lock */
static NetworkInterface ethernet = { .name = ETHERNET, .automatic = true }; /* what was chosen. With `changing` */

const Value interface_values[] = {
    { "name", VALUE_TEXT, .offset = offsetof(Interface, name) },
    { "connected", VALUE_BOOL, .offset = offsetof(Interface, connected) },
    { "automatic", VALUE_BOOL, .offset = offsetof(Interface, automatic), .help = "the router gives the addresses" },
    { "address", VALUE_TEXT, .offset = offsetof(Interface, texts.address) },
    { "prefix", VALUE_UNSIGNED, .offset = offsetof(Interface, texts.prefix), .help = "24 is 255.255.255.0" },
    { "gateway", VALUE_TEXT, .offset = offsetof(Interface, texts.gateway) },
    { "name_server", VALUE_TEXT, .offset = offsetof(Interface, texts.name_server) },
    { 0 },
};

/* ---- The keys ---- */

typedef enum { CONNECTED, AUTOMATIC, ADDRESS, GATEWAY, NAME_SERVER, PREFIX, KEYS } KeyId;

static const struct {
    const char *name;
    DbType type; /* a DB_TEXT has ADDRESS_SIZE bytes */
    size_t offset;
} keys[KEYS] = {
    [CONNECTED] = { "connected", DB_BOOL, offsetof(Interface, connected) },
    [AUTOMATIC] = { "automatic", DB_BOOL, offsetof(Interface, automatic) },
    [ADDRESS] = { "address", DB_TEXT, offsetof(Interface, texts.address) },
    [GATEWAY] = { "gateway", DB_TEXT, offsetof(Interface, texts.gateway) },
    [NAME_SERVER] = { "name_server", DB_TEXT, offsetof(Interface, texts.name_server) },
    [PREFIX] = { "prefix", DB_INT, offsetof(Interface, texts.prefix) },
};

/* KEYS: there is none with this name. */
static KeyId find_key(const char *name)
{
    int id = 0;

    while (id < KEYS && strcmp(keys[id].name, name) != 0)
        id++;
    return (KeyId)id;
}

static void *place_of(Interface *i, KeyId id)
{
    return (char *)i + keys[id].offset;
}

static bool same_value(Interface *a, Interface *b, KeyId id)
{
    const void *one = place_of(a, id), *other = place_of(b, id);

    switch (keys[id].type) {
    case DB_BOOL: return *(const bool *)one == *(const bool *)other;
    case DB_INT: return *(const unsigned *)one == *(const unsigned *)other;
    default: return strcmp(one, other) == 0;
    }
}

/* ---- Looking ---- */

static Error update_ethernet(Resource *resource, const DbChange *changes);
static Error list_keys(Resource *resource, const char *inside, Names *names);
static Error get_key(Resource *resource, const char *key, DbValue *value);

/* With net_lock. NULL: it was never there. */
static Interface *find_interface(const char *name)
{
    Interface *i = interfaces;

    while (i && strcmp(i->name, name) != 0)
        i = i->next;
    return i;
}

/* The same with net_lock, which is only left to get memory: with `changing` nobody else makes one. */
static Interface *find_or_create(const char *name)
{
    Interface *i = find_interface(name), **last = &interfaces;

    if (i)
        return i;
    unlock(&net_lock);
    i = mem_alloc(sizeof *i);
    lock(&net_lock);
    if (!i)
        return NULL;
    *i = (Interface){ .resource = { .type = RESOURCE_DATABASE, .list = list_keys, .get = get_key } };
    if (strcmp(name, ETHERNET) == 0)
        i->resource.update = update_ethernet;
    strcpy(i->name, name);
    while (*last)
        last = &(*last)->next;
    *last = i;
    return i;
}

/* With net_lock. */
static void see(Interface *i, const NetworkInterface *now)
{
    Interface before = *i;

    i->present = now != NULL;
    i->connected = now && now->connected;
    i->automatic = now && now->automatic;
    address_texts_show(now, &i->texts);
    for (int id = 0; id < KEYS; id++)
        if (!same_value(&before, i, (KeyId)id))
            resolver_changed(&i->resource, keys[id].name);
    if (i->connected && i->texts.address[0] &&
        !(before.connected && strcmp(before.texts.address, i->texts.address) == 0))
        net_clock_ask_soon();
    if (before.present != i->present)
        net_interfaces_changed(i->name);
}

static const NetworkInterface *find_in(const NetworkInterface *list, unsigned count, const char *name)
{
    for (unsigned i = 0; i < count; i++)
        if (strcmp(list[i].name, name) == 0)
            return &list[i];
    return NULL;
}

/* With `changing`. */
static Error look(void)
{
    NetworkInterface list[NET_INTERFACES];
    unsigned count = 0;
    Device *d;
    Error e = OK;

    if (net_begin(&d) == OK) {
        e = network_interfaces(d, list, NET_INTERFACES, &count);
        net_end(d);
    }
    if (e != OK)
        return e;
    if (count > NET_INTERFACES)
        count = NET_INTERFACES;
    lock(&net_lock);
    for (unsigned n = 0; n < count; n++)
        if (!find_or_create(list[n].name))
            e = ERROR_NO_MEMORY;
    for (Interface *i = interfaces; i; i = i->next)
        see(i, find_in(list, count, i->name));
    unlock(&net_lock);
    return e;
}

Error interfaces_refresh(void)
{
    lock(&changing);
    Error e = look();
    unlock(&changing);
    return e;
}

/* ---- Ethernet's address ---- */

/* Of the right type and size. Only puts it in `to`. */
static Error put_change(const DbChange *change, Interface *to)
{
    KeyId id = find_key(change->key);

    if (id == KEYS)
        return ERROR_NOT_FOUND;
    if (id == CONNECTED || change->action != DB_SET)
        return ERROR_NOT_SUPPORTED;
    if (id != AUTOMATIC)
        return address_texts_put(&to->texts, change->key, &change->value);
    if (change->value.type != DB_BOOL)
        return ERROR_BAD_REQUEST;
    to->automatic = change->value.boolean;
    return OK;
}

/* What the changes make of the present values. */
static Error read_changes(const Interface *present, const DbChange *changes, NetworkInterface *to)
{
    Interface wanted = *present;
    bool any_address = false;

    for (const DbChange *c = changes; c->action; c++) {
        Error e = put_change(c, &wanted);

        if (e != OK)
            return e;
        any_address |= find_key(c->key) != AUTOMATIC;
    }
    if (wanted.automatic) {
        *to = (NetworkInterface){ .name = ETHERNET, .automatic = true };
        return any_address ? ERROR_BAD_REQUEST : OK;
    }
    return address_texts_read(&wanted.texts, ETHERNET, to) ? ERROR_BAD_REQUEST : OK;
}

static void save(const NetworkInterface *chosen)
{
    AddressTexts texts;

    address_texts_show(chosen, &texts);
    settings_save_text(SAVED_ADDRESS, texts.address);
    if (chosen->automatic)
        return;
    settings_save_int(SAVED_PREFIX, texts.prefix);
    settings_save_text(SAVED_GATEWAY, texts.gateway);
    settings_save_text(SAVED_NAME_SERVER, texts.name_server);
}

/* With `changing`. */
static Error tell_driver(const NetworkInterface *chosen)
{
    Device *d;
    Error e = net_begin(&d);

    if (e == OK) {
        e = network_set_interface(d, chosen);
        net_end(d);
    }
    return e;
}

static Error update_ethernet(Resource *resource, const DbChange *changes)
{
    NetworkInterface wanted;

    lock(&changing);
    lock(&net_lock);
    Interface present = *(Interface *)resource;
    bool can_save = net_can_save;
    unlock(&net_lock);
    Error e = present.present ? read_changes(&present, changes, &wanted) : ERROR_GONE;
    if (e == OK)
        e = tell_driver(&wanted);
    if (e == OK) {
        ethernet = wanted;
        if (can_save)
            save(&wanted); /* with `changing`, so that the last change is also the last one saved */
        Error seen = look(); /* so that who changed it reads it back */
        if (seen != OK)
            log_error("net", "the interfaces can't be read: %s", error_text(seen));
    }
    unlock(&changing);
    return e;
}

void interfaces_read_settings(void)
{
    AddressTexts saved = { 0 };
    NetworkInterface chosen = { .name = ETHERNET, .automatic = true };

    settings_text(SAVED_ADDRESS, saved.address, sizeof saved.address, "");
    int64_t prefix = settings_int(SAVED_PREFIX, PREFIX_FIRST);
    settings_text(SAVED_GATEWAY, saved.gateway, sizeof saved.gateway, "");
    settings_text(SAVED_NAME_SERVER, saved.name_server, sizeof saved.name_server, "");
    saved.prefix = prefix >= PREFIX_MIN && prefix <= PREFIX_MAX ? (unsigned)prefix : 0;

    const char *wrong = *saved.address ? address_texts_read(&saved, ETHERNET, &chosen) : NULL;
    if (wrong) {
        log_error("net", SAVED "%s isn't right: the router gives Ethernet's address", wrong);
        chosen = (NetworkInterface){ .name = ETHERNET, .automatic = true };
    }
    lock(&changing);
    ethernet = chosen;
    unlock(&changing);
}

/* Also when it is automatic, since it may have been changed before the settings were ready. */
void interfaces_give(void)
{
    lock(&changing);
    Error e = tell_driver(&ethernet);
    if (e != OK && e != ERROR_GONE && !(e == ERROR_NOT_SUPPORTED && ethernet.automatic))
        log_error("net", "Ethernet doesn't take its address: %s", error_text(e));
    unlock(&changing);
}

/* ---- The databases ---- */

static Error list_keys(Resource *resource, const char *inside, Names *names)
{
    Error e = OK;

    (void)resource;
    if (*inside)
        return find_key(inside) == KEYS ? ERROR_NOT_FOUND : ERROR_WRONG_TYPE;
    for (int id = 0; id < KEYS && e == OK; id++)
        e = names_add(names, keys[id].name, NULL);
    return e;
}

static Error get_key(Resource *resource, const char *key, DbValue *value)
{
    KeyId id = find_key(key);
    Error e = OK;

    if (id == KEYS)
        return ERROR_NOT_FOUND;
    const void *place = place_of((Interface *)resource, id);
    value->type = keys[id].type;
    lock(&net_lock);
    if (value->type == DB_BOOL)
        value->boolean = *(const bool *)place;
    else if (value->type == DB_INT)
        value->integer = *(const unsigned *)place;
    else
        e = db_value_set_text(value, place);
    unlock(&net_lock);
    return e;
}

Error interfaces_list(Names *names)
{
    char present[NET_INTERFACES][sizeof interfaces->name];
    unsigned count = 0;
    Error e = OK;

    lock(&net_lock);
    for (const Interface *i = interfaces; i && count < NET_INTERFACES; i = i->next)
        if (i->present)
            strcpy(present[count++], i->name);
    unlock(&net_lock);
    for (unsigned i = 0; i < count && e == OK; i++)
        e = names_add(names, present[i], &(Details){ .type = RESOURCE_DATABASE });
    return e;
}

Error interface_open(const char *inside, Resource **resource)
{
    char name[sizeof interfaces->name];
    size_t length = strcspn(inside, "/");

    if (length >= sizeof name)
        return ERROR_FILE_NOT_FOUND;
    memcpy(name, inside, length);
    name[length] = '\0';
    lock(&net_lock);
    Interface *i = find_interface(name);
    Error e = !i || !i->present ? ERROR_FILE_NOT_FOUND : inside[length] ? ERROR_FILE_NOT_FOLDER : OK;
    unlock(&net_lock);
    if (e == OK)
        *resource = &i->resource;
    return e;
}

void interfaces_init(void)
{
    lock_init(&changing);
}
