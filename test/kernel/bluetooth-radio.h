/* For the tests of the module bluetooth: a fake radio that does what the test says, a fake NVRAM, a keyboard that can be
 * plugged in, and short forms for /dev/bluetooth/paired. */
#ifndef BLUETOOTH_RADIO_H
#define BLUETOOTH_RADIO_H

#include "settings-tests.h"

#include "bluetooth-keyboard.h"
#include "bluetooth/paired.h"
#include "devices/nvram.h"
#include "module.h"
#include "part.h"

#define NEARBY "/dev/bluetooth/nearby"
#define PAIRED "/dev/bluetooth/paired"
#define STORED "bt-paired"

/* ---- The radio ---- */

static Lock radio_lock; /* covers all of it */
static struct {
    bool on, searching, pairing, number_required;
    unsigned starts, searches, seconds, pairings;
    BluetoothAddress address; /* of the last pairing */
    unsigned count, lists;    /* the list, and how many came */
    BluetoothPairing list[PAIRED_MAX];
    unsigned mistakes; /* calls that a real driver would refuse */
    Error pair_error;
} radio;

static inline Error set_on(Device *d, bool on)
{
    (void)d;
    lock(&radio_lock);
    radio.on = on;
    if (!on)
        radio.searching = radio.pairing = false;
    unlock(&radio_lock);
    return OK;
}

static inline Error set_paired(Device *d, const BluetoothPairing *list, unsigned count)
{
    (void)d;
    CHECK(count <= PAIRED_MAX);
    lock(&radio_lock);
    memcpy(radio.list, list, count * sizeof *list);
    radio.count = count;
    radio.lists++;
    unlock(&radio_lock);
    return OK;
}

static inline Error start_search(Device *d, unsigned seconds)
{
    (void)d;
    lock(&radio_lock);
    radio.mistakes += !radio.on || radio.searching || radio.pairing;
    radio.searching = true;
    radio.searches++;
    radio.seconds = seconds;
    unlock(&radio_lock);
    return OK;
}

static inline Error stop_search(Device *d)
{
    (void)d;
    lock(&radio_lock);
    radio.mistakes += !radio.on;
    radio.searching = false;
    unlock(&radio_lock);
    return OK;
}

static inline Error pair(Device *d, const BluetoothAddress *address, bool number_required)
{
    (void)d;
    lock(&radio_lock);
    Error e = radio.pair_error;
    radio.pair_error = OK;
    radio.mistakes += !radio.on || radio.searching || radio.pairing;
    radio.pairing = e == OK;
    radio.pairings++;
    radio.address = *address;
    radio.number_required = number_required;
    unlock(&radio_lock);
    return e;
}

static inline Error stop_pairing(Device *d)
{
    (void)d;
    lock(&radio_lock);
    radio.mistakes += !radio.on;
    radio.pairing = false;
    unlock(&radio_lock);
    return OK;
}

static inline Error start_radio(void);
static inline void stop_radio(void)
{
    lock(&radio_lock);
    radio.on = radio.searching = radio.pairing = false;
    radio.count = 0;
    unlock(&radio_lock);
}

static BluetoothDriver radio_driver = {
    .common = { .part = { .name = "radio" }, .type = "bluetooth", .start = start_radio, .stop = stop_radio },
    .set_on = set_on,
    .set_paired = set_paired,
    .search = start_search,
    .stop_search = stop_search,
    .pair = pair,
    .stop_pairing = stop_pairing,
};
static Device *device;

static inline Error start_radio(void)
{
    device = device_add(&radio_driver.common, "a radio", NULL);
    lock(&radio_lock);
    radio.starts++;
    unlock(&radio_lock);
    return device ? OK : ERROR_NO_MEMORY;
}

static inline unsigned starts(void)
{
    lock(&radio_lock);
    unsigned count = radio.starts;
    unlock(&radio_lock);
    return count;
}

static inline bool is_searching(void)
{
    lock(&radio_lock);
    bool is = radio.searching;
    unlock(&radio_lock);
    return is;
}

static inline bool is_pairing(void)
{
    lock(&radio_lock);
    bool is = radio.pairing;
    unlock(&radio_lock);
    return is;
}

/* Is it at a pairing, and with this one? */
static inline bool is_pairing_with(unsigned number)
{
    lock(&radio_lock);
    bool is = radio.pairing && radio.address.bytes[5] == number;
    unlock(&radio_lock);
    return is;
}

static inline bool radio_has(unsigned count)
{
    lock(&radio_lock);
    bool has = radio.on && radio.count == count;
    unlock(&radio_lock);
    return has;
}

static inline unsigned lists(void)
{
    lock(&radio_lock);
    unsigned count = radio.lists;
    unlock(&radio_lock);
    return count;
}

/* ---- The NVRAM ---- */

static Lock nvram_lock; /* covers all of it */
static uint8_t *stored;
static size_t stored_size; /* 0: none */
static Error read_error;

static inline Error get_value_of(Device *d, const char *name, void *to, size_t size, size_t *got)
{
    (void)d;
    lock(&nvram_lock);
    Error e = strcmp(name, STORED) != 0 || stored_size == 0 ? ERROR_NVRAM_NO_VALUE : read_error;
    if (e == OK) {
        CHECK(stored_size <= size);
        memcpy(to, stored, stored_size);
        *got = stored_size;
    }
    unlock(&nvram_lock);
    return e;
}

static inline Error set_value_of(Device *d, const char *name, const void *from, size_t size)
{
    (void)d;
    CHECK(size <= NVRAM_VALUE_MAX);
    lock(&nvram_lock);
    if (strcmp(name, STORED) == 0) {
        memcpy(stored, from, size);
        stored_size = size;
    }
    unlock(&nvram_lock);
    return OK;
}

static inline Error start_nvram(void);
static inline void stop_nothing(void) {}

static NvramDriver nvram_fake = {
    .common = { .part = { .name = "values" }, .type = "nvram", .start = start_nvram, .stop = stop_nothing },
    .get = get_value_of,
    .set = set_value_of,
};

static inline Error start_nvram(void)
{
    return device_add(&nvram_fake.common, "values", NULL) ? OK : ERROR_NO_MEMORY;
}

/* How many pairings it has. */
static inline unsigned saved_count(void)
{
    lock(&nvram_lock);
    unsigned count = stored_size ? stored[1] : 0;
    unlock(&nvram_lock);
    return count;
}

/* ---- Help ---- */

static Database *paired;

static inline BluetoothAddress address_of(unsigned number)
{
    return (BluetoothAddress){ { 0xc0, 0, 0, 0, 0, (uint8_t)number }, true };
}

/* "C0:00:00:00:00:07/state"; field "": all of it. The last eight stay. */
static inline const char *key(unsigned number, const char *field)
{
    static char keys[8][40];
    static unsigned next;
    char *text = keys[next++ % 8];

    snprintf(text, sizeof keys[0], "C0:00:00:00:00:%02X%s%s", number, *field ? "/" : "", field);
    return text;
}

static inline void found(unsigned number, const char *name, BluetoothKind kind, int signal)
{
    BluetoothPeer peer = { .address = address_of(number), .kind = kind, .signal = (int8_t)signal };

    snprintf(peer.name, sizeof peer.name, "%s", name);
    bluetooth_nearby_event(device, &peer);
}

static inline void connect(unsigned number, bool connected)
{
    BluetoothAddress address = address_of(number);

    bluetooth_connected_event(device, &address, connected);
}

/* The driver ends the pairing. permanent: the peer's address from now on. */
static inline void end_well(unsigned permanent, const char *name)
{
    BluetoothPairing pairing = { .peer = { .address = address_of(permanent) }, .keys_size = 3, .keys = { 1, 2, 3 } };

    snprintf(pairing.peer.name, sizeof pairing.peer.name, "%s", name);
    lock(&radio_lock);
    radio.pairing = false;
    unlock(&radio_lock);
    bluetooth_paired_event(device, OK, &pairing);
}

static inline void end_badly(Error e)
{
    lock(&radio_lock);
    radio.pairing = false;
    unlock(&radio_lock);
    bluetooth_paired_event(device, e, NULL);
}

static inline Error change(DbChange change)
{
    Error e = db_change(paired, &change);

    if (e == OK)
        e = db_flush(paired);
    if (e != OK)
        db_undo(paired);
    return e;
}

static inline Error add_key(const char *which)
{
    Error e = db_set_empty(paired, which, DB_OBJECT);

    if (e == OK)
        e = db_flush(paired);
    if (e != OK)
        db_undo(paired);
    return e;
}

static inline Error add(unsigned number)
{
    return add_key(key(number, ""));
}

static inline Error forget(unsigned number)
{
    return change((DbChange){ .action = DB_REMOVE, .key = key(number, "") });
}

static inline bool state_is(unsigned number, const char *state)
{
    return text_is(paired, key(number, "state"), state);
}

static inline bool failed_with(unsigned number, const char *error)
{
    return state_is(number, "failed") && text_is(paired, key(number, "error"), error) &&
           type_error(paired, key(number, "number")) == ERROR_NOT_FOUND;
}

/* Added, and the driver is at it. */
static inline void start_pairing(unsigned number)
{
    CHECK(add(number) == OK && state_is(number, "pairing"));
    WAIT_SOON(is_pairing());
    CHECK(is_pairing() && !is_searching());
}

static inline void pair_well(unsigned number)
{
    found(number, "one", BLUETOOTH_KEYBOARD, -80);
    start_pairing(number);
    end_well(number, "one");
    CHECK(state_is(number, "connected"));
}

static inline void set_setting(const char *name, bool value)
{
    Database *settings = open_db("/dev/bluetooth/settings", OPEN_WRITE);

    CHECK(db_set_bool(settings, name, value) == OK && db_close(settings) == OK);
}

static inline bool part_says(const char *name, bool expected)
{
    PartValue value;
    ValueData data;

    CHECK(part_value_find(part_find("bluetooth"), name, &value) && part_value_read(&value, &data) == OK);
    return data.boolean == expected;
}

static inline bool heard_of(Stream *changes)
{
    size_t got;

    return stream_read(changes, NULL, 0, &got, 0) == OK;
}

static inline unsigned count_in(Database *db)
{
    Keys *keys;
    char name[32];
    DbValue value = { 0 };
    unsigned count = 0;

    CHECK(db_keys_start(db, "", &keys) == OK);
    while (db_keys_next(keys, name, sizeof name, &value) == OK)
        count++;
    db_keys_end(keys);
    return count;
}

/* ---- The start ---- */

static inline bool is_there(void)
{
    Database *db = NULL;
    Error e = db_open(PAIRED, OPEN_READ, &db, NULL, 0);

    if (db)
        db_abandon(db);
    return e == OK;
}

/* The kernel's modules above these drivers. Before it, the test fills `stored`. */
static inline void start_bluetooth(void)
{
    static Driver *all[] = { &radio_driver.common, &nvram_fake.common, &fake_keyboard_driver.common, NULL };

    resolver_init();
    modules_init();
    drivers_start(all);
    fs_start();
    settings_start();
    WAIT_SOON(is_there());
    paired = open_db(PAIRED, OPEN_WRITE);
}

static inline void init_fakes(void)
{
    lock_init(&radio_lock);
    lock_init(&nvram_lock);
    stored = mem_alloc(NVRAM_VALUE_MAX);
    CHECK(stored != NULL);
}

#endif
