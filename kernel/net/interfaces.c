#include "net/interfaces.h"

#include <string.h>

#include "log.h"
#include "net/internal.h"
#include "net/net-clock.h"
#include "resolver.h"
#include "settings.h"

#define ETHERNET "ethernet" /* the only one that can be changed here */
#define PREFIX_MIN 1
#define PREFIX_MAX 30 /* more leaves no room for two computers */
#define PREFIX_FIRST 24

#define SAVED_ADDRESS "net/ethernet_address" /* "": automatic, and then the others don't count */
#define SAVED_PREFIX "net/ethernet_prefix"
#define SAVED_GATEWAY "net/ethernet_gateway"
#define SAVED_NAME_SERVER "net/ethernet_name_server"

Interface *interfaces;
static Lock changing; /* held while the driver is asked or told, so that what was last seen is the newest. Before net_lock */
static NetworkInterface ethernet = { .name = ETHERNET, .automatic = true }; /* what was chosen. With `changing` */

const Value interface_values[] = {
    { "name", VALUE_TEXT, .offset = offsetof(Interface, name) },
    { "connected", VALUE_BOOL, .offset = offsetof(Interface, connected) },
    { "automatic", VALUE_BOOL, .offset = offsetof(Interface, automatic), .help = "the router gives the addresses" },
    { "address", VALUE_TEXT, .offset = offsetof(Interface, address) },
    { "prefix", VALUE_UNSIGNED, .offset = offsetof(Interface, prefix), .help = "24 is 255.255.255.0" },
    { "gateway", VALUE_TEXT, .offset = offsetof(Interface, gateway) },
    { "name_server", VALUE_TEXT, .offset = offsetof(Interface, name_server) },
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
    [ADDRESS] = { "address", DB_TEXT, offsetof(Interface, address) },
    [GATEWAY] = { "gateway", DB_TEXT, offsetof(Interface, gateway) },
    [NAME_SERVER] = { "name_server", DB_TEXT, offsetof(Interface, name_server) },
    [PREFIX] = { "prefix", DB_INT, offsetof(Interface, prefix) },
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

static void show_address(const NetworkAddress *from, char text[ADDRESS_SIZE])
{
    static const uint8_t none[sizeof from->bytes];
    NetworkAddress address = *from;

    address.port = 0; /* so that the text has none */
    text[0] = '\0';
    if (memcmp(address.bytes, none, sizeof none) != 0)
        address_to_text(&address, text);
}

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
    i->prefix = now ? now->prefix : 0;
    i->address[0] = i->gateway[0] = i->name_server[0] = '\0';
    if (now) {
        show_address(&now->address, i->address);
        show_address(&now->gateway, i->gateway);
        show_address(&now->name_server, i->name_server);
    }
    for (int id = 0; id < KEYS; id++)
        if (!same_value(&before, i, (KeyId)id))
            resolver_changed(&i->resource, keys[id].name);
    if (i->connected && i->address[0] && !(before.connected && strcmp(before.address, i->address) == 0))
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

/* An IPv4 address in numbers. */
static bool read_address(const char *text, NetworkAddress *to)
{
    static const uint8_t none[4];
    Destination read;

    if (host_is_localhost(text) || !host_from_text(text, &read) || read.host[0] || read.address.v6 ||
        memcmp(read.address.bytes, none, sizeof none) == 0)
        return false;
    *to = read.address;
    return true;
}

static bool read_address_or_none(const char *text, NetworkAddress *to)
{
    *to = (NetworkAddress){ 0 };
    return !*text || read_address(text, to);
}

/* KEYS: it can be used, and is in `to`. Or the first key that is wrong. */
static KeyId read_fixed(const Interface *from, NetworkInterface *to)
{
    *to = (NetworkInterface){ .name = ETHERNET, .prefix = (uint8_t)from->prefix };
    if (!read_address(from->address, &to->address))
        return ADDRESS;
    if (from->prefix < PREFIX_MIN || from->prefix > PREFIX_MAX)
        return PREFIX;
    if (!read_address_or_none(from->gateway, &to->gateway))
        return GATEWAY;
    return read_address_or_none(from->name_server, &to->name_server) ? KEYS : NAME_SERVER;
}

/* Of the right type and size. Only puts it in `to`. */
static Error put_change(const DbChange *change, Interface *to)
{
    KeyId id = find_key(change->key);
    const DbValue *value = &change->value;

    if (id == KEYS)
        return ERROR_NOT_FOUND;
    if (id == CONNECTED || change->action != DB_SET)
        return ERROR_NOT_SUPPORTED;
    if (value->type != keys[id].type)
        return ERROR_BAD_REQUEST;
    if (id == AUTOMATIC) {
        to->automatic = value->boolean;
    } else if (id == PREFIX) {
        if (value->integer < PREFIX_MIN || value->integer > PREFIX_MAX)
            return ERROR_BAD_REQUEST;
        to->prefix = (unsigned)value->integer;
    } else {
        if (strlen(value->text) >= ADDRESS_SIZE)
            return ERROR_BAD_REQUEST;
        strcpy(place_of(to, id), value->text);
    }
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
    return read_fixed(&wanted, to) == KEYS ? OK : ERROR_BAD_REQUEST;
}

static void save(const NetworkInterface *chosen)
{
    char text[ADDRESS_SIZE];

    show_address(&chosen->address, text);
    settings_save_text(SAVED_ADDRESS, text);
    if (chosen->automatic)
        return;
    settings_save_int(SAVED_PREFIX, chosen->prefix);
    show_address(&chosen->gateway, text);
    settings_save_text(SAVED_GATEWAY, text);
    show_address(&chosen->name_server, text);
    settings_save_text(SAVED_NAME_SERVER, text);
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
    static const char *const saved_as[KEYS] = {
        [ADDRESS] = SAVED_ADDRESS, [PREFIX] = SAVED_PREFIX, [GATEWAY] = SAVED_GATEWAY,
        [NAME_SERVER] = SAVED_NAME_SERVER,
    };
    Interface saved = { 0 };
    NetworkInterface chosen;

    settings_text(SAVED_ADDRESS, saved.address, sizeof saved.address, "");
    int64_t prefix = settings_int(SAVED_PREFIX, PREFIX_FIRST);
    settings_text(SAVED_GATEWAY, saved.gateway, sizeof saved.gateway, "");
    settings_text(SAVED_NAME_SERVER, saved.name_server, sizeof saved.name_server, "");
    saved.prefix = prefix >= PREFIX_MIN && prefix <= PREFIX_MAX ? (unsigned)prefix : 0;

    KeyId wrong = *saved.address ? read_fixed(&saved, &chosen) : ADDRESS;
    if (*saved.address && wrong != KEYS)
        log_error("net", "%s isn't right: the router gives Ethernet's address", saved_as[wrong]);
    lock(&changing);
    ethernet = wrong == KEYS ? chosen : (NetworkInterface){ .name = ETHERNET, .automatic = true };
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
