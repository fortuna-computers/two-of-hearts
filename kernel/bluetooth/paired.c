#include "bluetooth/paired.h"

#include <stdio.h>
#include <string.h>

#include "bluetooth/internal.h"
#include "devices/nvram.h"
#include "log.h"
#include "stored.h"
#include "utilities/utf8.h"

#define STORED_NAME "bt-paired"
#define KEY_LENGTH 17 /* "C4:12:F5:0A:33:01" */

struct Paired {
    Paired *next; /* first, for the list of the part */
    char key[KEY_LENGTH + 1];
    BluetoothAddress address; /* the key's: the one that it was added with */
    BluetoothPairing pairing; /* with the permanent address, which may be another */
    bool connected;
};

/* All with bluetooth_lock. The list is in the order in which they were paired. */
Paired *paired_first;
static bool unsaved;    /* the NVRAM has another list */
static bool not_given; /* the driver has another list */

static const char *const kind_names[] = { "keyboard", "mouse", "other", NULL };

const Value paired_values[] = {
    { "name", VALUE_TEXT, .offset = offsetof(Paired, pairing.peer.name) },
    { "address", VALUE_TEXT, .offset = offsetof(Paired, key), .help = "its key in /dev/bluetooth/paired" },
    { "kind", VALUE_NAMED, .offset = offsetof(Paired, pairing.peer.kind), .names = kind_names },
    { "connected", VALUE_BOOL, .offset = offsetof(Paired, connected) },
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
    for (const Paired *p = paired_first; p; p = p->next) {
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

static void write_key(Paired *p)
{
    const uint8_t *b = p->address.bytes;

    snprintf(p->key, sizeof p->key, "%02X:%02X:%02X:%02X:%02X:%02X", b[0], b[1], b[2], b[3], b[4], b[5]);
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
        *p = (Paired){ 0 };
        bool good = take_paired(&from, p);
        write_key(p);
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

/* After a failure the list is empty, so nothing can be forgotten, and what the NVRAM has isn't written over. */
void paired_load(void)
{
    uint8_t *bytes = mem_alloc(NVRAM_VALUE_MAX);
    size_t size = 0;
    Paired *first = NULL;
    Error e = bytes ? stored_get(STORED_NAME, bytes, NVRAM_VALUE_MAX, &size) : ERROR_NO_MEMORY;

    if (e == OK)
        e = list_from_bytes(bytes, size, &first);
    mem_free(bytes);
    if (e == ERROR_BAD_TEXT)
        log_error("bluetooth", "the list of what is paired is damaged, and ignored");
    else if (e != OK && e != ERROR_NVRAM_NO_VALUE)
        log_error("bluetooth", "the list of what is paired can't be read: %s", error_text(e));
    lock(&bluetooth_lock);
    paired_first = first;
    not_given = true;
    unlock(&bluetooth_lock);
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
    bool needed = unsaved;
    unlock(&bluetooth_lock);
    if (!needed)
        return;

    uint8_t *bytes = mem_alloc(LIST_BYTES + NVRAM_VALUE_MAX);
    Error e = ERROR_NO_MEMORY;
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

static void set_connected(Paired *p, bool connected)
{
    if (p->connected == connected)
        return;
    p->connected = connected;
    resolver_changed(&paired_resource, p->key);
}

void paired_all_away(void)
{
    for (Paired *p = paired_first; p; p = p->next)
        set_connected(p, false);
}

void paired_connected(const BluetoothAddress *address, bool connected)
{
    for (Paired *p = paired_first; p; p = p->next) {
        const BluetoothAddress *its = &p->pairing.peer.address;

        if (its->random == address->random && memcmp(its->bytes, address->bytes, sizeof its->bytes) == 0)
            set_connected(p, connected);
    }
}

/* ---- The database ---- */

typedef enum { NAME, KIND, STATE, FIELDS } Field;
static const char *const field_names[FIELDS] = { "name", "kind", "state" };

static char to_capital(char c)
{
    return c >= 'a' && c <= 'f' ? (char)(c - 'a' + 'A') : c;
}

/* The link to the one that a key such as "C4:12:F5:0A:33:01/name" is of, or to NULL. field: "name", or "" for all of
 * it. With bluetooth_lock. */
static Paired **find_link(const char *key, const char **field)
{
    Paired **link = &paired_first;

    for (; *link; link = &(*link)->next) {
        size_t same = 0;

        while (same < KEY_LENGTH && to_capital(key[same]) == (*link)->key[same])
            same++;
        if (same == KEY_LENGTH && (key[same] == '\0' || key[same] == '/')) {
            *field = key[same] ? key + same + 1 : "";
            break;
        }
    }
    return link;
}

static Field find_field(const char *name)
{
    int field = 0;

    while (field < FIELDS && strcmp(field_names[field], name) != 0)
        field++;
    return (Field)field;
}

/* Copied, so that no lock is held while they are told. */
static Error list_all(Names *names)
{
    char keys[PAIRED_MAX][KEY_LENGTH + 1];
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
    Error e = OK;

    (void)resource;
    if (!*inside)
        return list_all(names);
    lock(&bluetooth_lock);
    bool found = *find_link(inside, &field);
    unlock(&bluetooth_lock);
    if (!found || (*field && find_field(field) == FIELDS))
        return ERROR_NOT_FOUND;
    if (*field)
        return ERROR_WRONG_TYPE;
    for (int i = 0; i < FIELDS && e == OK; i++)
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
    value->type = DB_TEXT;
    switch (find_field(name)) {
    case NAME: return db_value_set_text(value, p->pairing.peer.name);
    case KIND: return db_value_set_text(value, kind_names[p->pairing.peer.kind]);
    case STATE: return db_value_set_text(value, p->connected ? "connected" : "away");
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

/* Only a whole one can be removed. With bluetooth_lock. */
static Error check_change(const DbChange *change)
{
    const char *field;

    if (change->action != DB_REMOVE)
        return ERROR_NOT_SUPPORTED;
    if (!*find_link(change->key, &field))
        return ERROR_NOT_FOUND;
    return !*field ? OK : find_field(field) != FIELDS ? ERROR_NOT_SUPPORTED : ERROR_NOT_FOUND;
}

static Error check_changes(const DbChange *changes)
{
    Error e = OK;

    for (const DbChange *c = changes; c->action && e == OK; c++)
        e = check_change(c);
    return e;
}

/* With bluetooth_lock. */
static void forget(const char *key)
{
    const char *field;
    Paired **link = find_link(key, &field), *p = *link;

    if (!p) /* twice in the same update */
        return;
    log_info("bluetooth", "%s forgotten: \"%s\"", p->key, p->pairing.peer.name);
    *link = p->next;
    mem_free(p);
    unsaved = not_given = true;
}

static Error update_paired(Resource *resource, const DbChange *changes)
{
    (void)resource;
    lock(&bluetooth_lock);
    Error e = check_changes(changes);
    for (const DbChange *c = changes; c->action && e == OK; c++)
        forget(c->key);
    unlock(&bluetooth_lock);
    bluetooth_wake();
    return e;
}

Resource paired_resource = {
    .type = RESOURCE_DATABASE, .list = list_paired, .get = get_paired, .update = update_paired,
};
