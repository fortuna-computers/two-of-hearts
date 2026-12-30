#include <string.h>

#include "log.h"
#include "net/internal.h"
#include "net/wifi.h"
#include "resolver.h"
#include "resolver/db-key.h"
#include "utilities/utf8.h"

#define NEARBY_MAX 64
#define SILENT_US (60 * UINT64_C(1000000))

NearbyNetwork *nearby_networks;

const Value nearby_values[] = {
    { "name", VALUE_TEXT, .offset = offsetof(NearbyNetwork, network.name) },
    { "signal", VALUE_INT, .offset = offsetof(NearbyNetwork, network.signal), .help = "in dBm: -40 is strong" },
    { "needs_password", VALUE_BOOL, .offset = offsetof(NearbyNetwork, network.needs_password) },
    { 0 },
};

/* ---- Names ---- */

/* They come from the air, and may be any bytes. A hidden network has none. What isn't text can't be a key. */
bool wifi_name_is_right(const char *name)
{
    for (const char *c = name; *c; c++)
        if ((unsigned char)*c < ' ' || *c == 0x7f)
            return false;
    return *name && utf8_valid(name, strlen(name));
}

const char *wifi_key(const char *name, char key[WIFI_KEY_SIZE])
{
    db_key_write(name, key, WIFI_KEY_SIZE); /* at most two bytes for each one */
    return key;
}

/* ---- What was found ---- */

static void tell(const NearbyNetwork *n)
{
    char key[WIFI_KEY_SIZE];

    resolver_changed(&wifi_nearby_database, wifi_key(n->network.name, key));
}

/* Where the pointer to it is; that of the end if it isn't there. */
static NearbyNetwork **find_link(const char *name)
{
    NearbyNetwork **link = &nearby_networks;

    while (*link && strcmp((*link)->network.name, name) != 0)
        link = &(*link)->next;
    return link;
}

static void remove_nearby(NearbyNetwork **link)
{
    NearbyNetwork *n = *link;

    *link = n->next;
    tell(n);
    mem_free(n);
}

/* If there are too many, the one silent for longest gives its place. */
static void make_room(void)
{
    NearbyNetwork **oldest = &nearby_networks;
    unsigned count = 0;

    for (NearbyNetwork **link = &nearby_networks; *link; link = &(*link)->next) {
        count++;
        if ((*link)->heard_us < (*oldest)->heard_us)
            oldest = link;
    }
    if (count >= NEARBY_MAX)
        remove_nearby(oldest);
}

void nearby_heard(const WifiNetwork *network)
{
    if (!*find_link(network->name))
        make_room();
    NearbyNetwork **link = find_link(network->name), *n = *link;
    bool is_new = !n;
    if (is_new) {
        n = mem_alloc(sizeof *n);
        if (!n)
            return; /* it will be heard again */
        *n = (NearbyNetwork){ 0 };
        *link = n;
    }
    bool same = !is_new && n->network.signal == network->signal &&
                n->network.needs_password == network->needs_password;
    n->network = *network;
    n->heard_us = net_now_us();
    if (!same)
        tell(n);
}

uint64_t nearby_expire(uint64_t now_us)
{
    uint64_t next_us = UINT64_MAX;

    for (NearbyNetwork **link = &nearby_networks; *link;) {
        uint64_t end_us = (*link)->heard_us + SILENT_US;

        if (end_us <= now_us) {
            remove_nearby(link);
            continue;
        }
        if (end_us < next_us)
            next_us = end_us;
        link = &(*link)->next;
    }
    return next_us;
}

void nearby_forget_all(void)
{
    while (nearby_networks)
        remove_nearby(&nearby_networks);
}

/* ---- The database ---- */

/* The names are copied first, so that net_lock isn't held while they are given. */
static Error list_names(Names *names)
{
    char (*list)[WIFI_NAME_SIZE] = mem_alloc(NEARBY_MAX * sizeof *list);
    unsigned count = 0;
    Error e = OK;

    if (!list)
        return ERROR_NO_MEMORY;
    lock(&net_lock);
    for (const NearbyNetwork *n = nearby_networks; n && count < NEARBY_MAX; n = n->next)
        strcpy(list[count++], n->network.name);
    unlock(&net_lock);
    for (unsigned i = 0; i < count && e == OK; i++)
        e = names_add(names, list[i], NULL);
    mem_free(list);
    return e;
}

/* *n: a copy. *field: what comes after its name, or NULL. */
static Error find_copy(const char *key, NearbyNetwork *n, const char **field)
{
    char name[WIFI_NAME_SIZE];

    if (db_key_next(&key, name, sizeof name) != OK)
        return ERROR_NOT_FOUND;
    *field = key;
    lock(&net_lock);
    const NearbyNetwork *found = *find_link(name);
    if (found)
        *n = *found;
    unlock(&net_lock);
    return found ? OK : ERROR_NOT_FOUND;
}

static Error get_value(Resource *database, const char *key, DbValue *value)
{
    NearbyNetwork n;
    const char *field;
    Error e = *key ? find_copy(key, &n, &field) : ERROR_NOT_FOUND;

    (void)database;
    if (e != OK)
        return e;
    if (!field) {
        value->type = DB_OBJECT;
    } else if (strcmp(field, "signal") == 0) {
        value->type = DB_INT;
        value->integer = n.network.signal;
    } else if (strcmp(field, "needs_password") == 0) {
        value->type = DB_BOOL;
        value->boolean = n.network.needs_password;
    } else {
        return ERROR_NOT_FOUND;
    }
    return OK;
}

static Error list_nearby(Resource *database, const char *inside, Names *names)
{
    DbValue value = { 0 };

    if (!*inside)
        return list_names(names);
    Error e = get_value(database, inside, &value);
    if (e != OK)
        return e;
    if (value.type != DB_OBJECT)
        return ERROR_WRONG_TYPE;
    e = names_add(names, "signal", NULL);
    return e == OK ? names_add(names, "needs_password", NULL) : e;
}

/* The last one that had it open closed it. */
static void close_nearby(Resource *database)
{
    (void)database;
    net_wifi_want_nearby(false);
}

Resource wifi_nearby_database = {
    .type = RESOURCE_DATABASE, .list = list_nearby, .get = get_value, .close = close_nearby,
};
