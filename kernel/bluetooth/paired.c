#include "bluetooth/paired.h"

#include <stdio.h>
#include <string.h>

#include "bluetooth/internal.h"
#include "bluetooth/pairing.h"
#include "bluetooth/peer.h"
#include "devices/nvram.h"
#include "log.h"
#include "stored.h"
#include "utilities/utf8.h"

#define STORED_NAME "bt-paired"
#define FAILED_MAX 8 /* of those that were never paired */
#define LIST_MAX (PAIRED_MAX + FAILED_MAX + 1) /* and one that is being paired */

typedef enum { AWAY, CONNECTED, PAIRING, FAILED } State;
static const char *const state_names[] = { "away", "connected", "pairing", "failed", NULL };

struct Paired {
    Paired *next; /* first, for the list of the part */
    char key[PEER_KEY_SIZE];
    BluetoothAddress address; /* the key's: the one that it was added with */
    BluetoothPairing pairing; /* with the permanent address, which may be another. Before the first pairing, only what
                               * was nearby */
    bool is_paired;           /* there are keys; only these are saved and given to the driver */
    bool connected;
    bool in_progress;         /* it is being paired, maybe again */
    char number[11];          /* to be typed on it now, or "" */
    const char *error;        /* why the last pairing failed, or NULL. Until it connects */
    State state;              /* what follows from these */
};

/* All with bluetooth_lock. The list is in the order in which they were paired, or failed. */
Paired *paired_first;
static bool unsaved;   /* the NVRAM has another list */
static bool not_given; /* the driver has another list */
static bool unread;    /* the NVRAM may have a list that couldn't be read */

const Value paired_values[] = {
    { "name", VALUE_TEXT, .offset = offsetof(Paired, pairing.peer.name) },
    { "address", VALUE_TEXT, .offset = offsetof(Paired, key), .help = "its key in /dev/bluetooth/paired" },
    { "kind", VALUE_NAMED, .offset = offsetof(Paired, pairing.peer.kind), .names = peer_kind_names },
    { "state", VALUE_NAMED, .offset = offsetof(Paired, state), .names = state_names },
    { 0 },
};

/* ---- The bytes in the NVRAM ----
 * The format, how many, and for each: its key's address, the peer's address, name and kind, the size of its keys, and
 * only so many bytes of them. Its signal means nothing later. */

#define FORMAT 1
#define HEADER_BYTES 2
#define ADDRESS_BYTES (sizeof((BluetoothAddress *)0)->bytes + 1)
#define PAIRING_BYTES (2 * ADDRESS_BYTES + sizeof((BluetoothPeer *)0)->name + 1 + 2) /* without the keys */
#define LIST_BYTES (HEADER_BYTES + PAIRED_MAX * (PAIRING_BYTES + sizeof((BluetoothPairing *)0)->keys))
_Static_assert(LIST_BYTES <= NVRAM_VALUE_MAX, "a full list fits in one value");

static uint8_t *put(uint8_t *to, const void *from, size_t size)
{
    memcpy(to, from, size);
    return to + size;
}

static uint8_t *put_address(uint8_t *to, const BluetoothAddress *address)
{
    to = put(to, address->bytes, sizeof address->bytes);
    *to++ = address->random;
    return to;
}

static uint8_t *put_paired(uint8_t *to, const Paired *p)
{
    const BluetoothPairing *pairing = &p->pairing;

    to = put_address(to, &p->address);
    to = put_address(to, &pairing->peer.address);
    to = put(to, pairing->peer.name, sizeof pairing->peer.name);
    *to++ = (uint8_t)pairing->peer.kind;
    *to++ = (uint8_t)pairing->keys_size;
    *to++ = (uint8_t)(pairing->keys_size >> 8);
    return put(to, pairing->keys, pairing->keys_size);
}

/* Returns how many bytes it wrote, at most LIST_BYTES. With bluetooth_lock. */
static size_t list_to_bytes(uint8_t *bytes)
{
    uint8_t *to = bytes + HEADER_BYTES;

    bytes[0] = FORMAT;
    bytes[1] = 0;
    for (const Paired *p = paired_first; p; p = p->next)
        if (p->is_paired) {
            to = put_paired(to, p);
            bytes[1]++;
        }
    return (size_t)(to - bytes);
}

typedef struct {
    const uint8_t *at;
    size_t left;
} Bytes;

static bool take(Bytes *from, void *to, size_t size)
{
    if (size > from->left)
        return false;
    memcpy(to, from->at, size);
    from->at += size;
    from->left -= size;
    return true;
}

static bool take_address(Bytes *from, BluetoothAddress *address)
{
    uint8_t random;

    if (!take(from, address->bytes, sizeof address->bytes) || !take(from, &random, 1) || random > 1)
        return false;
    address->random = random;
    return true;
}

static bool take_paired(Bytes *from, Paired *p)
{
    BluetoothPeer *peer = &p->pairing.peer;
    uint8_t kind, size[2];

    if (!take_address(from, &p->address) || !take_address(from, &peer->address) ||
        !take(from, peer->name, sizeof peer->name) || !take(from, &kind, 1) || !take(from, size, sizeof size))
        return false;
    if (!memchr(peer->name, '\0', sizeof peer->name) || !utf8_valid(peer->name, strlen(peer->name)) ||
        kind > BLUETOOTH_OTHER)
        return false;
    peer->kind = (BluetoothKind)kind;
    p->pairing.keys_size = (uint16_t)(size[0] | size[1] << 8);
    return p->pairing.keys_size <= sizeof p->pairing.keys && take(from, p->pairing.keys, p->pairing.keys_size);
}

static void free_list(Paired *first)
{
    while (first) {
        Paired *next = first->next;

        mem_free(first);
        first = next;
    }
}

static bool has_key(const Paired *first, const char *key)
{
    while (first && strcmp(first->key, key) != 0)
        first = first->next;
    return first;
}

/* ERROR_BAD_TEXT: they aren't such a list. After an error *first is NULL. */
static Error list_from_bytes(const uint8_t *bytes, size_t size, Paired **first)
{
    Bytes from = { bytes, size };
    uint8_t header[HEADER_BYTES];
    Paired **last = first;
    Error e = OK;

    *first = NULL;
    if (!take(&from, header, sizeof header) || header[0] != FORMAT || header[1] > PAIRED_MAX)
        return ERROR_BAD_TEXT;
    for (unsigned i = 0; i < header[1] && e == OK; i++) {
        Paired *p = mem_alloc(sizeof *p);

        if (!p) {
            e = ERROR_NO_MEMORY;
            break;
        }
        *p = (Paired){ .is_paired = true };
        bool good = take_paired(&from, p);
        peer_write_key(&p->address, p->key);
        if (!good || has_key(*first, p->key))
            e = ERROR_BAD_TEXT;
        *last = p;
        last = &p->next;
    }
    if (e == OK && from.left > 0)
        e = ERROR_BAD_TEXT;
    if (e != OK) {
        free_list(*first);
        *first = NULL;
    }
    return e;
}

/* ---- For the thread ---- */

/* After an error *first is NULL. */
static Error read_list(Paired **first)
{
    uint8_t *bytes = mem_alloc(NVRAM_VALUE_MAX);
    size_t size = 0;
    Error e = bytes ? stored_get(STORED_NAME, bytes, NVRAM_VALUE_MAX, &size) : ERROR_NO_MEMORY;

    *first = NULL;
    if (e == OK)
        e = list_from_bytes(bytes, size, first);
    mem_free(bytes);
    if (e == ERROR_BAD_TEXT)
        log_error("bluetooth", "the list of what is paired is damaged, and ignored");
    return e == ERROR_NVRAM_NO_VALUE || e == ERROR_BAD_TEXT ? OK : e;
}

/* If it can't be read the list is empty, so nothing can be forgotten, and what the NVRAM has isn't written over. */
void paired_load(void)
{
    Paired *first;
    Error e = read_list(&first);

    if (e != OK)
        log_error("bluetooth", "the list of what is paired can't be read: %s", error_text(e));
    lock(&bluetooth_lock);
    paired_first = first;
    not_given = true;
    unread = e != OK;
    unlock(&bluetooth_lock);
}

/* With bluetooth_lock. */
static unsigned count_paired(void)
{
    unsigned count = 0;

    for (const Paired *p = paired_first; p; p = p->next)
        count += p->is_paired;
    return count;
}

/* With bluetooth_lock. */
static bool is_known(const Paired *old)
{
    for (const Paired *p = paired_first; p; p = p->next)
        if (strcmp(p->key, old->key) == 0 ||
            (p->is_paired && peer_same_address(&p->pairing.peer.address, &old->pairing.peer.address)))
            return true;
    return false;
}

/* The ones of a list that could only be read later go in front, as many as there is room for. */
static void add_old(Paired *old)
{
    lock(&bluetooth_lock);
    Paired **link = &paired_first;
    unsigned count = count_paired();
    while (old) {
        Paired *next = old->next;
        if (count < PAIRED_MAX && !is_known(old)) {
            old->next = *link;
            *link = old;
            link = &old->next;
            count++;
            resolver_changed(&paired_resource, old->key);
        } else {
            mem_free(old);
        }
        old = next;
    }
    not_given = true;
    unread = false;
    unlock(&bluetooth_lock);
    bluetooth_wake();
}

/* Reads first: a write may disturb the picture, and a value that can't be read isn't lost. */
static Error write_if_different(const uint8_t *bytes, size_t size, uint8_t *present)
{
    size_t present_size = 0;
    Error e = stored_get(STORED_NAME, present, NVRAM_VALUE_MAX, &present_size);

    if (e == OK && present_size == size && memcmp(present, bytes, size) == 0)
        return OK;
    return e == OK || e == ERROR_NVRAM_NO_VALUE ? stored_set(STORED_NAME, bytes, size) : e;
}

void paired_save(void)
{
    lock(&bluetooth_lock);
    bool needed = unsaved, read_first = unread;
    unlock(&bluetooth_lock);
    if (!needed)
        return;

    Paired *old = NULL;
    Error e = read_first ? read_list(&old) : OK;
    if (e == OK && read_first)
        add_old(old);
    uint8_t *bytes = e == OK ? mem_alloc(LIST_BYTES + NVRAM_VALUE_MAX) : NULL;
    if (e == OK && !bytes)
        e = ERROR_NO_MEMORY;
    if (bytes) {
        lock(&bluetooth_lock);
        size_t size = list_to_bytes(bytes);
        unsaved = false;
        unlock(&bluetooth_lock);
        e = write_if_different(bytes, size, bytes + LIST_BYTES);
        mem_free(bytes);
    }
    if (e != OK)
        log_error("bluetooth", "the list of what is paired is not saved: %s", error_text(e));
}

Error paired_give(Device *d)
{
    unsigned count = 0;

    lock(&bluetooth_lock);
    bool needed = not_given;
    unlock(&bluetooth_lock);
    if (!needed)
        return OK;

    BluetoothPairing *list = mem_alloc(PAIRED_MAX * sizeof *list);
    if (!list)
        return ERROR_NO_MEMORY;
    lock(&bluetooth_lock);
    for (const Paired *p = paired_first; p; p = p->next)
        if (p->is_paired)
            list[count++] = p->pairing;
    not_given = false;
    unlock(&bluetooth_lock);
    Error e = bluetooth_set_paired(d, list, count);
    mem_free(list);
    return e;
}

/* ---- For the events ---- */

void paired_driver_started(void)
{
    not_given = true;
}

/* After any change of it. */
static void show(Paired *p)
{
    if (p->connected)
        p->error = NULL;
    p->state = p->in_progress ? PAIRING : p->connected ? CONNECTED : p->error ? FAILED : AWAY;
    resolver_changed(&paired_resource, p->key);
}

static void set_connected(Paired *p, bool connected)
{
    if (p->connected == connected)
        return;
    p->connected = connected;
    show(p);
}

void paired_all_away(void)
{
    for (Paired *p = paired_first; p; p = p->next)
        set_connected(p, false);
}

void paired_connected(const BluetoothAddress *address, bool connected)
{
    for (Paired *p = paired_first; p; p = p->next)
        if (p->is_paired && peer_same_address(&p->pairing.peer.address, address))
            set_connected(p, connected);
}

/* ---- For the pairing ---- */

/* The link to the one that a key such as "C4:12:F5:0A:33:01/name" is of, or to NULL. field: as peer_key_matches. */
static Paired **find_link(const char *key, const char **field)
{
    Paired **link = &paired_first;

    while (*link && !peer_key_matches(key, (*link)->key, field))
        link = &(*link)->next;
    return link;
}

static void take_out(Paired *p)
{
    Paired **link = &paired_first;

    while (*link != p)
        link = &(*link)->next;
    *link = p->next;
}

static void put_last(Paired *p)
{
    Paired **link = &paired_first;

    while (*link)
        link = &(*link)->next;
    *link = p;
    p->next = NULL;
}

bool paired_is_connected(const char *key, const BluetoothAddress *address)
{
    const char *field;

    for (const Paired *p = paired_first; p; p = p->next)
        if (p->connected &&
            (peer_key_matches(key, p->key, &field) || peer_same_address(&p->pairing.peer.address, address)))
            return true;
    return false;
}

/* NULL: all are connected. */
static Paired *oldest_away(const Paired *except)
{
    Paired *p = paired_first;

    while (p && (p == except || !p->is_paired || p->connected))
        p = p->next;
    return p;
}

Error paired_begin(const BluetoothPeer *peer, bool for_start, Paired **begun)
{
    char key[PEER_KEY_SIZE];
    const char *field;

    peer_write_key(&peer->address, key);
    Paired *p = *find_link(key, &field);
    if (!(p && p->is_paired) && count_paired() >= PAIRED_MAX && !(for_start && oldest_away(NULL)))
        return ERROR_NO_MEMORY;
    if (!p) {
        p = mem_alloc(sizeof *p);
        if (!p)
            return ERROR_NO_MEMORY;
        *p = (Paired){ .address = peer->address };
        memcpy(p->key, key, sizeof p->key);
        put_last(p);
    }
    if (!p->is_paired)
        p->pairing.peer = *peer;
    p->in_progress = true;
    p->error = NULL;
    show(p);
    *begun = p;
    return OK;
}

void paired_show_number(Paired *p, uint32_t number)
{
    snprintf(p->number, sizeof p->number, "%06u", (unsigned)number);
    show(p);
}

static void end_progress(Paired *p)
{
    p->in_progress = false;
    p->number[0] = '\0';
    not_given = true; /* or else the driver would keep one that it paired too late, or drop the earlier pairing */
}

/* The same peer, added before with another address. */
static void forget_older(const Paired *new)
{
    for (Paired *p = paired_first, *next; p; p = next) {
        next = p->next;
        if (p == new || !p->is_paired || !peer_same_address(&p->pairing.peer.address, &new->pairing.peer.address))
            continue;
        log_info("bluetooth", "%s is now %s", p->key, new->key);
        take_out(p);
        resolver_changed(&paired_resource, p->key);
        mem_free(p);
    }
}

/* For a new one when 8 were paired. Never more than one, and the new one is a keyboard for who has none: so if all have
 * connected meanwhile, the oldest goes. */
static void make_room(const Paired *new)
{
    if (count_paired() <= PAIRED_MAX)
        return;
    Paired *p = oldest_away(new);
    for (p = p ? p : paired_first; p == new || !p->is_paired;)
        p = p->next;
    log_info("bluetooth", "%s forgotten, to make room: \"%s\"", p->key, p->pairing.peer.name);
    take_out(p);
    resolver_changed(&paired_resource, p->key);
    mem_free(p);
}

void paired_succeeded(Paired *p, const BluetoothPairing *pairing, bool connected)
{
    BluetoothPeer before = p->pairing.peer;

    p->pairing = *pairing;
    peer_check_name(&p->pairing.peer);
    if (!p->pairing.peer.name[0])
        memcpy(p->pairing.peer.name, before.name, sizeof before.name);
    p->is_paired = true;
    p->connected = connected;
    end_progress(p);
    unsaved = true;
    forget_older(p);
    make_room(p);
    take_out(p);
    put_last(p);
    log_info("bluetooth", "%s paired: \"%s\"", p->key, p->pairing.peer.name);
    show(p);
}

static void limit_failed(void)
{
    Paired *oldest = NULL;
    unsigned count = 0;

    for (Paired *p = paired_first; p; p = p->next)
        if (!p->is_paired && !p->in_progress) {
            oldest = oldest ? oldest : p;
            count++;
        }
    if (count <= FAILED_MAX)
        return;
    take_out(oldest);
    resolver_changed(&paired_resource, oldest->key);
    mem_free(oldest);
}

void paired_failed(Paired *p, const char *error, bool undone)
{
    if (undone)
        p->connected = false;
    log_info("bluetooth", "%s not paired: %s", p->key, error);
    p->error = error;
    end_progress(p);
    if (!p->is_paired) {
        take_out(p);
        put_last(p);
        limit_failed();
    }
    show(p);
}

void paired_withdraw(Paired *p)
{
    end_progress(p);
    if (p->is_paired) {
        show(p);
        return;
    }
    take_out(p);
    resolver_changed(&paired_resource, p->key);
    mem_free(p);
}

bool paired_may_be(const Paired *p, const BluetoothAddress *address)
{
    for (const Paired *other = paired_first; other; other = other->next)
        if (other != p && other->is_paired && peer_same_address(&other->pairing.peer.address, address))
            return false;
    return true;
}

/* ---- For the start without a keyboard ---- */

unsigned paired_keyboards(const char **name)
{
    unsigned count = 0;

    for (const Paired *p = paired_first; p; p = p->next)
        if (p->is_paired && p->pairing.peer.kind == BLUETOOTH_KEYBOARD) {
            *name = p->pairing.peer.name;
            count++;
        }
    return count;
}

const char *paired_name(const Paired *p)
{
    return p->pairing.peer.name;
}

const char *paired_number(const Paired *p)
{
    return p->number;
}

/* ---- The database ---- */

typedef enum { NAME, KIND, STATE, NUMBER, ERROR_TEXT, FIELDS } Field;
static const char *const field_names[FIELDS] = { "name", "kind", "state", "number", "error" };

static bool has_field(const Paired *p, Field field)
{
    return field == NUMBER ? p->number[0] : field == ERROR_TEXT ? p->state == FAILED : true;
}

/* FIELDS: this one has no such value. */
static Field find_field(const Paired *p, const char *name)
{
    int field = 0;

    while (field < FIELDS && strcmp(field_names[field], name) != 0)
        field++;
    return field < FIELDS && has_field(p, (Field)field) ? (Field)field : FIELDS;
}

/* Copied, so that no lock is held while they are told. */
static Error list_all(Names *names)
{
    char keys[LIST_MAX][PEER_KEY_SIZE];
    unsigned count = 0;
    Error e = OK;

    lock(&bluetooth_lock);
    for (const Paired *p = paired_first; p; p = p->next)
        memcpy(keys[count++], p->key, sizeof keys[0]);
    unlock(&bluetooth_lock);
    for (unsigned i = 0; i < count && e == OK; i++)
        e = names_add(names, keys[i], NULL);
    return e;
}

static Error list_paired(Resource *resource, const char *inside, Names *names)
{
    const char *field;
    bool has[FIELDS];
    Error e = OK;

    (void)resource;
    if (!*inside)
        return list_all(names);
    lock(&bluetooth_lock);
    const Paired *p = *find_link(inside, &field);
    if (!p || (*field && find_field(p, field) == FIELDS))
        e = ERROR_NOT_FOUND;
    else if (*field)
        e = ERROR_WRONG_TYPE;
    for (int i = 0; i < FIELDS && e == OK; i++)
        has[i] = has_field(p, (Field)i);
    unlock(&bluetooth_lock);
    for (int i = 0; i < FIELDS && e == OK; i++)
        if (has[i])
            e = names_add(names, field_names[i], NULL);
    return e;
}

/* With bluetooth_lock. */
static Error get_field(const Paired *p, const char *name, DbValue *value)
{
    if (!*name) {
        value->type = DB_OBJECT;
        return OK;
    }
    switch (find_field(p, name)) {
    case NAME: return db_value_set_text(value, p->pairing.peer.name);
    case KIND: return db_value_set_text(value, peer_kind_names[p->pairing.peer.kind]);
    case STATE: return db_value_set_text(value, state_names[p->state]);
    case NUMBER: return db_value_set_text(value, p->number);
    case ERROR_TEXT: return db_value_set_text(value, p->error);
    default: return ERROR_NOT_FOUND;
    }
}

static Error get_paired(Resource *resource, const char *key, DbValue *value)
{
    const char *field;

    (void)resource;
    lock(&bluetooth_lock);
    const Paired *p = *find_link(key, &field);
    Error e = p ? get_field(p, field, value) : ERROR_NOT_FOUND;
    unlock(&bluetooth_lock);
    return e;
}

/* Of a change that adds one: an address, with an empty object. With bluetooth_lock. */
static Error check_added(const DbChange *change)
{
    const char *field;
    const Paired *p = *find_link(change->key, &field);

    if (p && find_field(p, field) != FIELDS)
        return ERROR_NOT_SUPPORTED;
    return peer_is_key(change->key) && change->value.type == DB_OBJECT ? OK : ERROR_BAD_REQUEST;
}

/* Only a whole one can be added or removed. With bluetooth_lock. */
static Error check_change(const DbChange *change)
{
    const char *field;

    if (change->action == DB_SET)
        return check_added(change);
    if (change->action != DB_REMOVE)
        return ERROR_NOT_SUPPORTED;
    const Paired *p = *find_link(change->key, &field);
    if (!p)
        return ERROR_NOT_FOUND;
    return !*field ? OK : find_field(p, field) != FIELDS ? ERROR_NOT_SUPPORTED : ERROR_NOT_FOUND;
}

/* *added: the key of the one to pair, which is then the only change, or NULL. With bluetooth_lock. */
static Error check_changes(const DbChange *changes, const char **added)
{
    unsigned count = 0;

    *added = NULL;
    for (const DbChange *c = changes; c->action; c++) {
        Error e = check_change(c);
        if (e != OK)
            return e;
        count++;
        if (c->action == DB_SET)
            *added = c->key;
    }
    return *added && count > 1 ? ERROR_BAD_REQUEST : OK;
}

/* With bluetooth_lock. */
static void forget(const char *key)
{
    const char *field;
    Paired *p = *find_link(key, &field);

    if (!p) /* twice in the same update */
        return;
    log_info("bluetooth", "%s forgotten: \"%s\"", p->key, p->pairing.peer.name);
    unsaved |= p->is_paired;
    not_given |= p->is_paired || p->in_progress;
    if (p->in_progress)
        pairing_give_up();
    take_out(p);
    mem_free(p);
}

static Error update_paired(Resource *resource, const DbChange *changes)
{
    const char *added;

    (void)resource;
    lock(&bluetooth_lock);
    Error e = check_changes(changes, &added);
    if (e == OK && added)
        e = pairing_start(added, false);
    for (const DbChange *c = changes; c->action && e == OK && !added; c++)
        forget(c->key);
    unlock(&bluetooth_lock);
    bluetooth_wake();
    return e;
}

Resource paired_resource = {
    .type = RESOURCE_DATABASE, .list = list_paired, .get = get_paired, .update = update_paired,
};
