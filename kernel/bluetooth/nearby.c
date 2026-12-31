#include "bluetooth/nearby.h"

#include <string.h>

#include "bluetooth/internal.h"
#include "bluetooth/pairing.h"
#include "bluetooth/peer.h"
#include "log.h"

#define ROUND_SECONDS 30 /* of each search; another follows it */
#define NOT_PAUSED UINT64_MAX

struct Nearby {
    Nearby *next; /* first, for the list of the part */
    char key[PEER_KEY_SIZE];
    BluetoothPeer peer;
    int signal; /* the peer's, for the part */
    bool close;
    uint64_t found_us; /* the first time */
    uint64_t heard_us; /* the last time */
};

/* All with bluetooth_lock. The list is in the order in which they were found. */
Nearby *nearby_peers_first;
bool nearby_peers_searching; /* the driver is */
static bool wanted;    /* somebody has the database open */
static bool wanted_for_start; /* there is no keyboard */
static uint64_t paused_us = NOT_PAUSED; /* since when */

const Value nearby_peers_values[] = {
    { "name", VALUE_TEXT, .offset = offsetof(Nearby, peer.name) },
    { "address", VALUE_TEXT, .offset = offsetof(Nearby, key), .help = "its key in /dev/bluetooth/nearby" },
    { "kind", VALUE_NAMED, .offset = offsetof(Nearby, peer.kind), .names = peer_kind_names },
    { "signal", VALUE_INT, .offset = offsetof(Nearby, signal), .help = "in dBm; 0: not known" },
    { "close", VALUE_BOOL, .offset = offsetof(Nearby, close), .help = "it may pair without a number" },
    { 0 },
};

/* ---- The search ---- */

void nearby_peers_opened(void)
{
    lock(&bluetooth_lock);
    wanted = true;
    unlock(&bluetooth_lock);
    bluetooth_wake();
}

static void close_nearby(Resource *resource)
{
    (void)resource;
    lock(&bluetooth_lock);
    wanted = false;
    unlock(&bluetooth_lock);
    bluetooth_wake();
}

void nearby_peers_search_for_start(bool search)
{
    wanted_for_start = search;
    bluetooth_wake();
}

Error nearby_peers_follow(Device *d)
{
    lock(&bluetooth_lock);
    bool search = (wanted || wanted_for_start) && !pairing_is_busy(), change = search != nearby_peers_searching;
    if (change)
        nearby_peers_searching = search; /* before the call, since its end may come at once */
    unlock(&bluetooth_lock);
    if (!change)
        return OK;
    Error e = search ? bluetooth_search(d, ROUND_SECONDS) : bluetooth_stop_search(d);
    if (e != OK && search) {
        lock(&bluetooth_lock);
        nearby_peers_searching = false;
        unlock(&bluetooth_lock);
    }
    return e;
}

void nearby_peers_search_ended(void)
{
    nearby_peers_searching = false;
    bluetooth_wake();
}

/* ---- The list. With bluetooth_lock ---- */

/* The link to the one that a key is of, or to NULL. field: as peer_key_matches. */
static Nearby **find_link(const char *key, const char **field)
{
    Nearby **link = &nearby_peers_first;

    while (*link && !peer_key_matches(key, (*link)->key, field))
        link = &(*link)->next;
    return link;
}

bool nearby_peers_find(const char *key, BluetoothPeer *peer)
{
    const char *field;
    const Nearby *n = *find_link(key, &field);

    if (n)
        *peer = n->peer;
    return n;
}

bool nearby_peers_is_close(const BluetoothPeer *peer)
{
    return peer->signal != 0 && peer->signal >= CLOSE_SIGNAL;
}

/* One without a signal is the weakest. */
static bool is_stronger(const BluetoothPeer *a, const BluetoothPeer *b)
{
    return a->signal != 0 && (b->signal == 0 || a->signal > b->signal);
}

bool nearby_peers_strongest_keyboard(uint64_t found_by_us, bool (*may_take)(const BluetoothPeer *),
                                     BluetoothPeer *peer)
{
    const Nearby *best = NULL;

    for (const Nearby *n = nearby_peers_first; n; n = n->next)
        if (n->peer.kind == BLUETOOTH_KEYBOARD && n->found_us <= found_by_us && may_take(&n->peer) &&
            (!best || is_stronger(&n->peer, &best->peer)))
            best = n;
    if (best)
        *peer = best->peer;
    return best;
}

static void take_out(Nearby **link)
{
    Nearby *n = *link;

    *link = n->next;
    resolver_changed(&nearby_peers_resource, n->key);
    mem_free(n);
}

static void make_room(void)
{
    Nearby **oldest = &nearby_peers_first;
    unsigned count = 0;

    for (Nearby **link = &nearby_peers_first; *link; link = &(*link)->next) {
        count++;
        if ((*link)->heard_us < (*oldest)->heard_us)
            oldest = link;
    }
    if (count >= NEARBY_MAX)
        take_out(oldest);
}

static Nearby *add(const char *key)
{
    make_room();
    Nearby *n = mem_alloc(sizeof *n), **link = &nearby_peers_first;
    if (!n) {
        log_error("bluetooth", "no memory for %s, which is nearby", key);
        return NULL;
    }
    *n = (Nearby){ 0 };
    memcpy(n->key, key, sizeof n->key);
    while (*link)
        link = &(*link)->next;
    *link = n;
    return n;
}

static bool same_peer(const BluetoothPeer *a, const BluetoothPeer *b)
{
    return peer_same_address(&a->address, &b->address) && strcmp(a->name, b->name) == 0 && a->kind == b->kind &&
           a->signal == b->signal;
}

void nearby_peers_found(const BluetoothPeer *peer, uint64_t now_us)
{
    BluetoothPeer now = *peer;
    char key[PEER_KEY_SIZE];
    const char *field;

    peer_check_name(&now);
    peer_write_key(&now.address, key);
    Nearby *n = *find_link(key, &field);
    bool is_new = !n;
    if (is_new)
        n = add(key);
    if (!n)
        return;
    if (!now.name[0]) /* it tells its name only now and then */
        memcpy(now.name, n->peer.name, sizeof now.name);
    bool changed = is_new || !same_peer(&n->peer, &now);
    n->peer = now;
    n->signal = now.signal;
    n->close = nearby_peers_is_close(&now);
    n->heard_us = now_us;
    if (is_new)
        n->found_us = now_us;
    if (changed)
        resolver_changed(&nearby_peers_resource, n->key);
    if (is_new)
        bluetooth_wake(); /* it waits for a time */
}

void nearby_peers_radio_off(void)
{
    nearby_peers_searching = false;
    while (nearby_peers_first)
        take_out(&nearby_peers_first);
}

void nearby_peers_pause(uint64_t now_us)
{
    paused_us = now_us;
}

void nearby_peers_resume(uint64_t now_us)
{
    for (Nearby *n = nearby_peers_first; n && paused_us != NOT_PAUSED; n = n->next) {
        uint64_t silent_us = paused_us > n->heard_us ? paused_us - n->heard_us : 0;

        n->heard_us = now_us - silent_us;
    }
    paused_us = NOT_PAUSED;
}

void nearby_peers_check_time(uint64_t now_us)
{
    Nearby **link = &nearby_peers_first;

    while (*link && paused_us == NOT_PAUSED)
        if (now_us >= (*link)->heard_us + NEARBY_SILENCE_US)
            take_out(link);
        else
            link = &(*link)->next;
}

uint64_t nearby_peers_due_us(void)
{
    uint64_t due_us = UINT64_MAX;

    for (const Nearby *n = nearby_peers_first; n && paused_us == NOT_PAUSED; n = n->next)
        if (n->heard_us + NEARBY_SILENCE_US < due_us)
            due_us = n->heard_us + NEARBY_SILENCE_US;
    return due_us;
}

/* ---- The database ---- */

typedef enum { NAME, KIND, SIGNAL, CLOSE, FIELDS } Field;
static const char *const field_names[FIELDS] = { "name", "kind", "signal", "close" };

static bool has_field(const Nearby *n, Field field)
{
    return field != SIGNAL || n->signal != 0;
}

/* FIELDS: this one has no such value. */
static Field find_field(const Nearby *n, const char *name)
{
    int field = 0;

    while (field < FIELDS && strcmp(field_names[field], name) != 0)
        field++;
    return field < FIELDS && has_field(n, (Field)field) ? (Field)field : FIELDS;
}

/* Copied, so that no lock is held while they are told. */
static Error list_all(Names *names)
{
    char(*keys)[PEER_KEY_SIZE] = mem_alloc(NEARBY_MAX * sizeof *keys);
    unsigned count = 0;
    Error e = OK;

    if (!keys)
        return ERROR_NO_MEMORY;
    lock(&bluetooth_lock);
    for (const Nearby *n = nearby_peers_first; n; n = n->next)
        memcpy(keys[count++], n->key, sizeof *keys);
    unlock(&bluetooth_lock);
    for (unsigned i = 0; i < count && e == OK; i++)
        e = names_add(names, keys[i], NULL);
    mem_free(keys);
    return e;
}

static Error list_nearby(Resource *resource, const char *inside, Names *names)
{
    const char *field;
    bool has[FIELDS];
    Error e = OK;

    (void)resource;
    if (!*inside)
        return list_all(names);
    lock(&bluetooth_lock);
    const Nearby *n = *find_link(inside, &field);
    if (!n || (*field && find_field(n, field) == FIELDS))
        e = ERROR_NOT_FOUND;
    else if (*field)
        e = ERROR_WRONG_TYPE;
    for (int i = 0; i < FIELDS && e == OK; i++)
        has[i] = has_field(n, (Field)i);
    unlock(&bluetooth_lock);
    for (int i = 0; i < FIELDS && e == OK; i++)
        if (has[i])
            e = names_add(names, field_names[i], NULL);
    return e;
}

/* With bluetooth_lock. */
static Error get_field(const Nearby *n, const char *name, DbValue *value)
{
    if (!*name) {
        value->type = DB_OBJECT;
        return OK;
    }
    switch (find_field(n, name)) {
    case NAME: return db_value_set_text(value, n->peer.name);
    case KIND: return db_value_set_text(value, peer_kind_names[n->peer.kind]);
    case SIGNAL:
        value->type = DB_INT;
        value->integer = n->signal;
        return OK;
    case CLOSE:
        value->type = DB_BOOL;
        value->boolean = n->close;
        return OK;
    default: return ERROR_NOT_FOUND;
    }
}

static Error get_nearby(Resource *resource, const char *key, DbValue *value)
{
    const char *field;

    (void)resource;
    lock(&bluetooth_lock);
    const Nearby *n = *find_link(key, &field);
    Error e = n ? get_field(n, field, value) : ERROR_NOT_FOUND;
    unlock(&bluetooth_lock);
    return e;
}

static Error refuse_update(Resource *resource, const DbChange *changes)
{
    (void)resource, (void)changes;
    return ERROR_NOT_SUPPORTED;
}

Resource nearby_peers_resource = {
    .type = RESOURCE_DATABASE, .list = list_nearby, .get = get_nearby, .update = refuse_update, .close = close_nearby,
};
