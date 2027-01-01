/* base2h: Bluetooth: the search, the paired ones and the radio, through the databases of /dev/bluetooth:
 * doc/internals/bluetooth.md. Pairing is in pairing.c. */
#include "bluetooth.h"

#include <stdlib.h>
#include <string.h>

#include "bluetooth-entry.h"
#include "changes.h"

#define SETTINGS "/dev/bluetooth/settings"

static B2hBluetoothKind kind_of(const char *text)
{
    if (strcmp(text, "keyboard") == 0)
        return B2H_KEYBOARD;
    return strcmp(text, "mouse") == 0 ? B2H_MOUSE : B2H_OTHER_DEVICE;
}

/* The name and kind, which both databases have. ERROR_NOT_FOUND: it has just gone. */
static Error read_peer(Database *db, const char *key, B2hBluetoothDevice *device)
{
    char kind[16];

    *device = (B2hBluetoothDevice){ 0 };
    strcpy(device->address, key);

    Error e = bluetooth_text(db, key, "name", device->name, sizeof device->name);

    if (e == OK)
        e = bluetooth_text(db, key, "kind", kind, sizeof kind);
    if (e == OK)
        device->kind = kind_of(kind);
    return e;
}

static Error read_found(Database *db, const char *key, B2hBluetoothDevice *device)
{
    char path[BLUETOOTH_KEY_SIZE];
    int64_t signal = 0;
    Error e = read_peer(db, key, device);

    if (e != OK)
        return e;
    strcpy(path, key);
    strcat(path, "/signal");
    e = res2h_db_get_int(db, path, &signal); /* missing if not known */
    if (e != OK && e != ERROR_NOT_FOUND)
        return e;
    device->signal = (int)signal;
    strcpy(path, key);
    strcat(path, "/close");
    return res2h_db_get_bool(db, path, &device->close);
}

/* ERROR_NOT_FOUND: it isn't paired, or has just gone. */
static Error read_paired(Database *db, const char *key, B2hBluetoothDevice *device)
{
    char state[16];
    Error e = read_peer(db, key, device);

    if (e == OK)
        e = bluetooth_text(db, key, "state", state, sizeof state);
    if (e != OK)
        return e;
    device->connected = strcmp(state, "connected") == 0;
    return device->connected || strcmp(state, "away") == 0 ? OK : ERROR_NOT_FOUND;
}

/* One device for each entry that `read` takes, at most `most`. */
static Error read_list(Database *db, Error (*read)(Database *, const char *, B2hBluetoothDevice *),
                       B2hBluetoothDevice *list, int most, int *count)
{
    Keys *keys;
    Error e = res2h_db_keys_start(db, "", &keys);

    if (e != OK)
        return e;
    while (e == OK && *count < most) {
        char key[BLUETOOTH_ADDRESS_SIZE];
        DbValue value = { 0 };

        e = res2h_db_keys_next(keys, key, sizeof key, &value);
        if (e != OK)
            break;
        e = read(db, key, &list[*count]);
        if (e == OK)
            ++*count;
        else if (e == ERROR_NOT_FOUND)
            e = OK;
    }
    res2h_db_keys_end(keys);
    return e == ERROR_KEYS_END ? OK : e;
}

/* ---- Searching ---- */

struct B2hBluetoothSearch {
    Database *nearby; /* the computer searches while it is open */
    Stream *changes;
    bool listed;
};

Error b2h_bluetooth_search_open(B2hBluetoothSearch **search)
{
    B2hBluetoothSearch *s = calloc(1, sizeof *s);

    *search = NULL;
    if (!s)
        return ERROR_NO_MEMORY;

    Error e = res2h_db_open(BLUETOOTH_NEARBY, OPEN_READ, &s->nearby, NULL, 0);

    /* Before the first list, so that no change is missed. */
    if (e == OK)
        e = res2h_db_subscribe(s->nearby, "", &s->changes);
    if (e != OK) {
        b2h_bluetooth_search_close(s);
        return e;
    }
    *search = s;
    return OK;
}

Error b2h_bluetooth_search_list(B2hBluetoothSearch *search, B2hBluetoothDevice *list, int most, int *count,
                                uint32_t limit_ms)
{
    *count = 0;

    Error e = changes_take(search->changes, search->listed ? limit_ms : 0);

    if (e != OK)
        return e;
    search->listed = true;
    return read_list(search->nearby, read_found, list, most, count);
}

void b2h_bluetooth_search_close(B2hBluetoothSearch *search)
{
    if (!search)
        return;
    if (search->changes)
        res2h_stream_close(search->changes);
    if (search->nearby)
        res2h_db_close(search->nearby);
    free(search);
}

Handle *b2h_bluetooth_search_handle(B2hBluetoothSearch *search)
{
    return HANDLE(search->changes);
}

/* ---- The paired ones, and the radio ---- */

Error b2h_bluetooth_paired(B2hBluetoothDevice *list, int most, int *count)
{
    Database *paired;

    *count = 0;

    Error e = res2h_db_open(BLUETOOTH_PAIRED, OPEN_READ, &paired, NULL, 0);

    if (e != OK)
        return e;
    e = read_list(paired, read_paired, list, most, count);
    res2h_db_close(paired);
    if (e != OK)
        *count = 0;
    return e;
}

/* Saves, and closes; what a failed save left is forgotten. */
static Error save_and_close(Database *db, Error e)
{
    if (e == OK)
        e = res2h_flush(HANDLE(db), NULL);
    res2h_db_undo(db);
    res2h_db_close(db);
    return e;
}

Error b2h_bluetooth_forget(const char *address)
{
    char key[BLUETOOTH_ADDRESS_SIZE];
    Database *paired;

    if (!bluetooth_address_key(address, key))
        return ERROR_BAD_REQUEST;

    Error e = res2h_db_open(BLUETOOTH_PAIRED, OPEN_WRITE, &paired, NULL, 0);

    return e == OK ? save_and_close(paired, res2h_db_remove(paired, key)) : e;
}

Error b2h_bluetooth_radio(bool on)
{
    Database *settings;
    Error e = res2h_db_open(SETTINGS, OPEN_WRITE, &settings, NULL, 0);

    return e == OK ? save_and_close(settings, res2h_db_set_bool(settings, "on", on)) : e;
}
