/* /dev/bluetooth: searching and pairing, with a fake radio that does what the test says. With the argument
 * "unreadable", the NVRAM has a pairing that can't be read at the start. */
#include "settings-tests.h"

#include "bluetooth/internal.h"
#include "bluetooth/nearby.h"
#include "bluetooth/paired.h"
#include "bluetooth/pairing.h"
#include "build/tests.h"
#include "devices/nvram.h"
#include "module.h"
#include "part.h"

#define NEARBY "/dev/bluetooth/nearby"
#define PAIRED "/dev/bluetooth/paired"
#define STORED "bt-paired"
#define SECOND_US 1000000
#define ROUNDS 300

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

static Error set_on(Device *d, bool on)
{
    (void)d;
    lock(&radio_lock);
    radio.on = on;
    if (!on)
        radio.searching = radio.pairing = false;
    unlock(&radio_lock);
    return OK;
}

static Error set_paired(Device *d, const BluetoothPairing *list, unsigned count)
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

static Error start_search(Device *d, unsigned seconds)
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

static Error stop_search(Device *d)
{
    (void)d;
    lock(&radio_lock);
    radio.mistakes += !radio.on;
    radio.searching = false;
    unlock(&radio_lock);
    return OK;
}

static Error pair(Device *d, const BluetoothAddress *address, bool number_required)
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

static Error stop_pairing(Device *d)
{
    (void)d;
    lock(&radio_lock);
    radio.mistakes += !radio.on;
    radio.pairing = false;
    unlock(&radio_lock);
    return OK;
}

static Error start_radio(void);
static void stop_radio(void)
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

static Error start_radio(void)
{
    device = device_add(&radio_driver.common, "a radio", NULL);
    lock(&radio_lock);
    radio.starts++;
    unlock(&radio_lock);
    return device ? OK : ERROR_NO_MEMORY;
}

static unsigned starts(void)
{
    lock(&radio_lock);
    unsigned count = radio.starts;
    unlock(&radio_lock);
    return count;
}

static bool is_searching(void)
{
    lock(&radio_lock);
    bool is = radio.searching;
    unlock(&radio_lock);
    return is;
}

static bool is_pairing(void)
{
    lock(&radio_lock);
    bool is = radio.pairing;
    unlock(&radio_lock);
    return is;
}

/* Is it at a pairing, and with this one? */
static bool is_pairing_with(unsigned number)
{
    lock(&radio_lock);
    bool is = radio.pairing && radio.address.bytes[5] == number;
    unlock(&radio_lock);
    return is;
}

static bool radio_has(unsigned count)
{
    lock(&radio_lock);
    bool has = radio.on && radio.count == count;
    unlock(&radio_lock);
    return has;
}

static unsigned lists(void)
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

static Error get_value_of(Device *d, const char *name, void *to, size_t size, size_t *got)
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

static Error set_value_of(Device *d, const char *name, const void *from, size_t size)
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

static Error start_nvram(void);
static void stop_nothing(void) {}

static NvramDriver nvram_fake = {
    .common = { .part = { .name = "values" }, .type = "nvram", .start = start_nvram, .stop = stop_nothing },
    .get = get_value_of,
    .set = set_value_of,
};

static Error start_nvram(void)
{
    return device_add(&nvram_fake.common, "values", NULL) ? OK : ERROR_NO_MEMORY;
}

/* How many pairings it has. */
static unsigned saved_count(void)
{
    lock(&nvram_lock);
    unsigned count = stored_size ? stored[1] : 0;
    unlock(&nvram_lock);
    return count;
}

/* ---- Help ---- */

static Database *paired;

static BluetoothAddress address_of(unsigned number)
{
    return (BluetoothAddress){ { 0xc0, 0, 0, 0, 0, (uint8_t)number }, true };
}

/* "C0:00:00:00:00:07/state"; field "": all of it. The last eight stay. */
static const char *key(unsigned number, const char *field)
{
    static char keys[8][40];
    static unsigned next;
    char *text = keys[next++ % 8];

    snprintf(text, sizeof keys[0], "C0:00:00:00:00:%02X%s%s", number, *field ? "/" : "", field);
    return text;
}

static void found(unsigned number, const char *name, BluetoothKind kind, int signal)
{
    BluetoothPeer peer = { .address = address_of(number), .kind = kind, .signal = (int8_t)signal };

    snprintf(peer.name, sizeof peer.name, "%s", name);
    bluetooth_nearby_event(device, &peer);
}

static void connect(unsigned number, bool connected)
{
    BluetoothAddress address = address_of(number);

    bluetooth_connected_event(device, &address, connected);
}

/* The driver ends the pairing. permanent: the peer's address from now on. */
static void end_well(unsigned permanent, const char *name)
{
    BluetoothPairing pairing = { .peer = { .address = address_of(permanent) }, .keys_size = 3, .keys = { 1, 2, 3 } };

    snprintf(pairing.peer.name, sizeof pairing.peer.name, "%s", name);
    lock(&radio_lock);
    radio.pairing = false;
    unlock(&radio_lock);
    bluetooth_paired_event(device, OK, &pairing);
}

static void end_badly(Error e)
{
    lock(&radio_lock);
    radio.pairing = false;
    unlock(&radio_lock);
    bluetooth_paired_event(device, e, NULL);
}

static Error change(DbChange change)
{
    Error e = db_change(paired, &change);

    if (e == OK)
        e = db_flush(paired);
    if (e != OK)
        db_undo(paired);
    return e;
}

static Error add_key(const char *which)
{
    Error e = db_set_empty(paired, which, DB_OBJECT);

    if (e == OK)
        e = db_flush(paired);
    if (e != OK)
        db_undo(paired);
    return e;
}

static Error add(unsigned number)
{
    return add_key(key(number, ""));
}

static Error forget(unsigned number)
{
    return change((DbChange){ .action = DB_REMOVE, .key = key(number, "") });
}

static bool state_is(unsigned number, const char *state)
{
    return text_is(paired, key(number, "state"), state);
}

static bool failed_with(unsigned number, const char *error)
{
    return state_is(number, "failed") && text_is(paired, key(number, "error"), error) &&
           type_error(paired, key(number, "number")) == ERROR_NOT_FOUND;
}

/* Added, and the driver is at it. */
static void start_pairing(unsigned number)
{
    CHECK(add(number) == OK && state_is(number, "pairing"));
    WAIT_SOON(is_pairing());
    CHECK(is_pairing() && !is_searching());
}

static void pair_well(unsigned number)
{
    found(number, "one", BLUETOOTH_KEYBOARD, -80);
    start_pairing(number);
    end_well(number, "one");
    CHECK(state_is(number, "connected"));
}

static void set_setting(const char *name, bool value)
{
    Database *settings = open_db("/dev/bluetooth/settings", OPEN_WRITE);

    CHECK(db_set_bool(settings, name, value) == OK && db_close(settings) == OK);
}

static bool part_says(const char *name, bool expected)
{
    PartValue value;
    ValueData data;

    CHECK(part_value_find(part_find("bluetooth"), name, &value) && part_value_read(&value, &data) == OK);
    return data.boolean == expected;
}

static bool heard_of(Stream *changes)
{
    size_t got;

    return stream_read(changes, NULL, 0, &got, 0) == OK;
}

static unsigned count_in(Database *db)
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

/* As if so much time had passed. */
static void after_us(uint64_t us)
{
    lock(&bluetooth_lock);
    nearby_peers_check_time(time_now_us() + us);
    pairing_check_time(time_now_us() + us);
    unlock(&bluetooth_lock);
}

/* ---- Searching ---- */

static void test_search(void)
{
    Database *first, *second;
    Stream *changes;

    CHECK(!is_searching() && part_says("searching", false));
    first = open_db(NEARBY, OPEN_READ);
    WAIT_SOON(is_searching());
    second = open_db(NEARBY, OPEN_READ);
    CHECK(radio.seconds == 30 && part_says("searching", true));

    /* Another round. */
    lock(&radio_lock);
    radio.searching = false;
    unlock(&radio_lock);
    bluetooth_search_ended_event(device);
    WAIT_SOON(is_searching());
    lock(&radio_lock);
    CHECK(radio.searching && radio.searches == 2);
    unlock(&radio_lock);

    CHECK(db_subscribe(first, "", &changes) == OK);
    CHECK(db_close(first) == OK && db_close(second) == OK);
    thread_sleep(50);
    CHECK(is_searching());
    CHECK(stream_close(changes) == OK);
    WAIT_SOON(!is_searching() && part_says("searching", false));
    lock(&radio_lock);
    CHECK(!radio.searching && radio.searches == 2);
    unlock(&radio_lock);
}

static void test_found(void)
{
    Database *nearby = open_db(NEARBY, OPEN_WRITE);
    Stream *changes;
    int64_t signal = 0;
    bool close = true;

    CHECK(db_subscribe(nearby, key(1, ""), &changes) == OK);
    found(1, "", BLUETOOTH_KEYBOARD, 0);
    CHECK(heard_of(changes) && file_is(NEARBY, "[\"C0:00:00:00:00:01\"]\nname = \"\"\nkind = \"keyboard\"\nclose = false\n"));
    CHECK(type_error(nearby, key(1, "signal")) == ERROR_NOT_FOUND);
    found(1, "RK302", BLUETOOTH_KEYBOARD, -61);
    CHECK(heard_of(changes) && text_is(nearby, "c0:00:00:00:00:01/name", "RK302"));
    CHECK(db_get_int(nearby, key(1, "signal"), &signal) == OK && signal == -61);
    CHECK(db_get_bool(nearby, key(1, "close"), &close) == OK && !close);
    found(1, "", BLUETOOTH_KEYBOARD, -61); /* the name stays */
    CHECK(!heard_of(changes) && text_is(nearby, key(1, "name"), "RK302"));
    found(1, "", BLUETOOTH_KEYBOARD, -60);
    CHECK(heard_of(changes) && db_get_bool(nearby, key(1, "close"), &close) == OK && close);
    found(2, "\xff bad", BLUETOOTH_MOUSE, -70);
    CHECK(!heard_of(changes) && text_is(nearby, key(2, "name"), "") && text_is(nearby, key(2, "kind"), "mouse"));
    CHECK(type_error(nearby, key(2, "none")) == ERROR_NOT_FOUND && type_error(nearby, key(3, "")) == ERROR_NOT_FOUND);

    CHECK(db_remove(nearby, key(1, "")) == OK && db_flush(nearby) == ERROR_NOT_SUPPORTED);
    db_undo(nearby);

    after_us(9 * SECOND_US);
    CHECK(count_in(nearby) == 2 && !heard_of(changes));
    after_us(10 * SECOND_US);
    CHECK(count_in(nearby) == 0 && heard_of(changes));
    CHECK(stream_close(changes) == OK && db_close(nearby) == OK);
}

static void test_many_found(void)
{
    Database *nearby = open_db(NEARBY, OPEN_READ);

    for (unsigned i = 1; i <= NEARBY_MAX; i++)
        found(i, "one of many", BLUETOOTH_OTHER, -70);
    CHECK(count_in(nearby) == NEARBY_MAX);
    thread_sleep(2); /* the time counts in microseconds, but 1 must be later than all */
    found(1, "", BLUETOOTH_OTHER, -70);
    found(NEARBY_MAX + 1, "the last", BLUETOOTH_OTHER, -70);
    CHECK(count_in(nearby) == NEARBY_MAX && type_error(nearby, key(2, "")) == ERROR_NOT_FOUND);
    CHECK(text_is(nearby, key(1, "name"), "one of many"));
    CHECK(text_is(nearby, key(NEARBY_MAX + 1, "name"), "the last"));
    after_us(10 * SECOND_US);
    CHECK(count_in(nearby) == 0 && db_close(nearby) == OK);
}

/* ---- Pairing ---- */

static void test_refused(void)
{
    static const char *const wrong[] = { "keyboard", "C0:00:00:00:00:0", "C0:00:00:00:00:011", "C0-00-00-00-00-01",
                                         "C0:00:00:00:00:0G", "C0:00:00:00:00:01/name" };
    DbChange text = { .action = DB_SET, .key = key(1, ""), .value = { .type = DB_TEXT, .text = "x" } };

    found(1, "RK302", BLUETOOTH_KEYBOARD, -70);
    found(2, "", BLUETOOTH_MOUSE, -70);
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        Error e = add_key(wrong[i]);
        CHECK(e == ERROR_BAD_REQUEST || (i == 5 && e == ERROR_NOT_FOUND)); /* what it is in must exist */
    }
    CHECK(change(text) == ERROR_BAD_REQUEST);
    CHECK(db_set_empty(paired, key(1, ""), DB_LIST) == OK && db_flush(paired) == ERROR_BAD_REQUEST);
    db_undo(paired);
    CHECK(db_set_empty(paired, key(1, ""), DB_OBJECT) == OK && db_set_text(paired, key(1, "name"), "x") == OK);
    CHECK(db_flush(paired) == ERROR_BAD_REQUEST);
    db_undo(paired);
    CHECK(db_set_empty(paired, key(1, ""), DB_OBJECT) == OK && db_set_empty(paired, key(2, ""), DB_OBJECT) == OK);
    CHECK(db_flush(paired) == ERROR_BAD_REQUEST);
    db_undo(paired);
    CHECK(add(3) == ERROR_NOT_FOUND && count_in(paired) == 0);
    set_setting("on", false);
    CHECK(add(1) == ERROR_BAD_REQUEST);
    set_setting("on", true);
    WAIT_SOON(radio_has(0));
    CHECK(count_in(paired) == 0 && part_says("pairing", false));
}

static void test_number(void)
{
    Database *nearby = open_db(NEARBY, OPEN_READ);
    Stream *changes;

    WAIT_SOON(is_searching());
    found(1, "RK302", BLUETOOTH_KEYBOARD, -61);
    CHECK(db_subscribe(paired, key(1, ""), &changes) == OK);
    start_pairing(1);
    lock(&radio_lock);
    CHECK(radio.address.bytes[5] == 1 && radio.address.random && radio.number_required);
    unlock(&radio_lock);
    CHECK(heard_of(changes) && part_says("pairing", true) && part_says("searching", false));
    CHECK(type_error(paired, key(1, "number")) == ERROR_NOT_FOUND);
    CHECK(type_error(paired, key(1, "error")) == ERROR_NOT_FOUND);
    bluetooth_type_number_event(device, 42);
    CHECK(heard_of(changes) && text_is(paired, key(1, "number"), "000042"));
    CHECK(file_is(PAIRED, "[\"C0:00:00:00:00:01\"]\nname = \"RK302\"\nkind = \"keyboard\"\nstate = \"pairing\"\n"
                          "number = \"000042\"\n"));

    /* Another, and the same again. Meanwhile silence means nothing. */
    found(2, "", BLUETOOTH_MOUSE, -50);
    CHECK(add(2) == ERROR_IN_USE && add(1) == ERROR_IN_USE);
    after_us(20 * SECOND_US);
    CHECK(count_in(nearby) == 2 && saved_count() == 0);

    connect(1, true);
    CHECK(state_is(1, "pairing"));
    end_well(1, ""); /* without its name, which was known */
    CHECK(heard_of(changes) && state_is(1, "connected") && text_is(paired, key(1, "name"), "RK302"));
    CHECK(type_error(paired, key(1, "number")) == ERROR_NOT_FOUND && part_says("pairing", false));
    WAIT_SOON(radio_has(1) && saved_count() == 1 && is_searching());
    CHECK(radio_has(1) && saved_count() == 1 && is_searching() && count_in(nearby) == 2);
    CHECK(add(1) == ERROR_BAD_REQUEST);
    CHECK(logged("000042") == 0 && logged("C0:00:00:00:00:01 paired: \"RK302\"\n") == 1);
    connect(1, false);
    CHECK(heard_of(changes) && state_is(1, "away"));
    CHECK(stream_close(changes) == OK && forget(1) == OK && db_close(nearby) == OK);
    WAIT_SOON(radio_has(0) && saved_count() == 0);
}

/* What number_required is. */
static bool needs_number(unsigned number, int signal)
{
    found(number, "", BLUETOOTH_MOUSE, signal);
    start_pairing(number);
    lock(&radio_lock);
    bool required = radio.number_required;
    unlock(&radio_lock);
    CHECK(forget(number) == OK);
    WAIT_SOON(!is_pairing());
    return required;
}

static void test_close(void)
{
    CHECK(needs_number(1, -61) && !needs_number(1, -60) && needs_number(1, 0));
    set_setting("pair_without_number", true);
    CHECK(!needs_number(1, -61) && !needs_number(1, 0));
    set_setting("pair_without_number", false);
    CHECK(needs_number(1, -61));
}

static void test_failing(void)
{
    found(1, "RK302", BLUETOOTH_KEYBOARD, -70);
    start_pairing(1);
    bluetooth_type_number_event(device, 999999);
    end_badly(ERROR_BLUETOOTH_NO_NUMBER);
    CHECK(failed_with(1, "too far: hold it closer and try again"));
    start_pairing(1);
    CHECK(type_error(paired, key(1, "error")) == ERROR_NOT_FOUND);
    end_badly(ERROR_BLUETOOTH_NOT_PAIRED);
    CHECK(failed_with(1, "a wrong number, or it went away"));

    /* The driver doesn't begin. */
    lock(&radio_lock);
    radio.pair_error = ERROR_BAD_REQUEST;
    unlock(&radio_lock);
    CHECK(add(1) == OK);
    WAIT_SOON(state_is(1, "failed"));
    CHECK(failed_with(1, "a wrong number, or it went away"));

    /* It never ends. */
    start_pairing(1);
    after_us(64 * SECOND_US);
    CHECK(state_is(1, "pairing"));
    after_us(65 * SECOND_US);
    CHECK(failed_with(1, "it took too long") && logged("bluetooth: ERROR: the driver doesn't say how a pairing ended") == 1);
    WAIT_SOON(!is_pairing());
    CHECK(!is_pairing());

    /* The radio is turned off. */
    start_pairing(1);
    set_setting("on", false);
    WAIT_SOON(state_is(1, "failed"));
    CHECK(failed_with(1, "the radio was turned off"));
    set_setting("on", true);
    WAIT_SOON(radio_has(0));

    /* The driver restarts, by hand and because it doesn't answer. */
    found(1, "RK302", BLUETOOTH_KEYBOARD, -70);
    start_pairing(1);
    CHECK(driver_restart(&radio_driver.common) == OK && failed_with(1, "the radio stopped"));
    WAIT_SOON(radio_has(0));
    found(1, "RK302", BLUETOOTH_KEYBOARD, -70);
    unsigned before = starts();
    lock(&radio_lock);
    radio.pair_error = ERROR_NO_ANSWER;
    unlock(&radio_lock);
    CHECK(add(1) == OK);
    /* The radio has nothing before the restart too, so the start is what tells that it is over. */
    WAIT_SOON(starts() > before && radio_has(0));
    CHECK(starts() > before && radio_has(0) && state_is(1, "failed"));

    /* At last. */
    pair_well(1);
    CHECK(type_error(paired, key(1, "error")) == ERROR_NOT_FOUND && forget(1) == OK);
    WAIT_SOON(radio_has(0) && saved_count() == 0);
    CHECK(saved_count() == 0);
}

/* Removed in the middle: what still comes for it means nothing. */
static void test_given_up(void)
{
    found(1, "", BLUETOOTH_KEYBOARD, -70);
    found(2, "", BLUETOOTH_KEYBOARD, -70);
    start_pairing(1);
    unsigned before = lists();
    CHECK(forget(1) == OK && count_in(paired) == 0 && add(2) == OK && state_is(2, "pairing"));
    WAIT_SOON(is_pairing_with(2));
    CHECK(is_pairing_with(2) && lists() > before); /* the driver disconnects the first, if it was too late */
    end_well(2, "two");
    CHECK(state_is(2, "connected") && forget(2) == OK);
    bluetooth_type_number_event(device, 5);
    end_badly(ERROR_BLUETOOTH_NOT_PAIRED);
    end_well(1, "late");
    CHECK(count_in(paired) == 0);
    WAIT_SOON(radio_has(0) && saved_count() == 0);
    CHECK(radio_has(0) && saved_count() == 0);
}

static void test_connected_before(void)
{
    /* It left before the end was told. */
    found(1, "", BLUETOOTH_KEYBOARD, -70);
    start_pairing(1);
    connect(9, true);
    connect(9, false);
    end_well(9, "nine");
    CHECK(state_is(1, "away"));
    connect(9, true);
    CHECK(state_is(1, "connected"));
    connect(9, false);

    /* It left and came back. */
    found(2, "", BLUETOOTH_KEYBOARD, -70);
    start_pairing(2);
    connect(8, false);
    connect(8, true);
    end_well(8, "eight");
    CHECK(state_is(2, "connected"));

    /* The keys of the entries stay, though the addresses differ. */
    WAIT_SOON(saved_count() == 2 && radio_has(2));
    lock(&radio_lock);
    CHECK(radio.count == 2 && radio.list[0].peer.address.bytes[5] == 9 && radio.list[1].peer.address.bytes[5] == 8);
    unlock(&radio_lock);
    paired_load(); /* as after a restart. What it had is lost, which only a test may do */
    CHECK(count_in(paired) == 2 && state_is(1, "away") && text_is(paired, key(2, "name"), "eight"));
    connect(8, true);
    CHECK(state_is(2, "connected"));
    connect(8, false);

    /* The same peer, found under another address. */
    found(3, "", BLUETOOTH_KEYBOARD, -70);
    start_pairing(3);
    end_well(9, "nine");
    CHECK(count_in(paired) == 2 && state_is(3, "connected") && type_error(paired, key(1, "")) == ERROR_NOT_FOUND);
    CHECK(forget(2) == OK && forget(3) == OK);
    WAIT_SOON(radio_has(0) && saved_count() == 0);
}

/* One that is paired, and away. */
static void test_again(void)
{
    pair_well(1);
    connect(1, false);
    WAIT_SOON(saved_count() == 1 && radio_has(1));
    start_pairing(1);
    unsigned before = lists();
    connect(1, true); /* the driver undoes it without another event */
    end_badly(ERROR_BLUETOOTH_NO_NUMBER);
    CHECK(failed_with(1, "too far: hold it closer and try again"));
    WAIT_SOON(lists() > before);
    CHECK(lists() > before && radio_has(1) && saved_count() == 1);
    connect(1, true);
    CHECK(state_is(1, "connected") && type_error(paired, key(1, "error")) == ERROR_NOT_FOUND);
    connect(1, false);
    CHECK(state_is(1, "away"));

    start_pairing(1);
    end_well(1, "new name");
    CHECK(state_is(1, "connected") && text_is(paired, key(1, "name"), "new name") && count_in(paired) == 1);
    CHECK(forget(1) == OK);
    WAIT_SOON(radio_has(0) && saved_count() == 0);
}

/* Of the driver's list, when it is full. */
static bool last_is(unsigned number)
{
    lock(&radio_lock);
    bool is = radio.list[PAIRED_MAX - 1].peer.address.bytes[5] == number;
    unlock(&radio_lock);
    return is;
}

static void test_limits(void)
{
    for (unsigned i = 1; i <= PAIRED_MAX; i++)
        pair_well(i);
    found(20, "", BLUETOOTH_KEYBOARD, -70);
    CHECK(add(20) == ERROR_NO_MEMORY && count_in(paired) == PAIRED_MAX);
    connect(1, false);
    start_pairing(1);
    end_well(1, "again");
    WAIT_SOON(radio_has(PAIRED_MAX) && last_is(1) && saved_count() == PAIRED_MAX);
    CHECK(radio_has(PAIRED_MAX) && last_is(1) && saved_count() == PAIRED_MAX);
    CHECK(forget(1) == OK && forget(2) == OK);

    /* Those that failed: at most 8, and they don't count among the paired ones. */
    for (unsigned i = 20; i < 29; i++) {
        found(i, "", BLUETOOTH_OTHER, -70);
        start_pairing(i);
        end_badly(ERROR_BLUETOOTH_NOT_PAIRED);
        CHECK(state_is(i, "failed"));
    }
    CHECK(count_in(paired) == 6 + 8 && type_error(paired, key(20, "")) == ERROR_NOT_FOUND && state_is(21, "failed"));
    pair_well(1);
    CHECK(count_in(paired) == 7 + 8);
    WAIT_SOON(radio_has(7) && saved_count() == 7);
    CHECK(radio_has(7) && saved_count() == 7);
    for (unsigned i = 1; i < 29; i++)
        CHECK(forget(i) == (i == 2 || (i > 8 && i < 21) ? ERROR_NOT_FOUND : OK));
    WAIT_SOON(radio_has(0) && saved_count() == 0);
    CHECK(count_in(paired) == 0);
}

/* ---- Several threads ---- */

static atomic_int running;
static unsigned ended; /* pairings. With radio_lock */

/* With the lock of the driver, as a real one, or else the event could come after the next call. */
static void end_if_running(int i)
{
    BluetoothPairing pairing = { .peer = { .address = address_of(1 + (unsigned)i % 3) } };

    lock(&radio_lock);
    if (radio.pairing) {
        bluetooth_type_number_event(device, (uint32_t)i);
        radio.pairing = false;
        bluetooth_paired_event(device, i % 2 ? ERROR_BLUETOOTH_NOT_PAIRED : OK, i % 2 ? NULL : &pairing);
        ended++;
    }
    if (radio.searching) {
        radio.searching = false;
        bluetooth_search_ended_event(device);
    }
    unlock(&radio_lock);
}

static void send_events(void *arg)
{
    (void)arg;
    for (int i = 0; i < ROUNDS; i++) {
        found(1 + (unsigned)i % 3, "", BLUETOOTH_KEYBOARD, -40 - i % 9);
        end_if_running(i);
        connect(1 + (unsigned)i % 3, i % 4 < 2);
        if (i % 16 == 0)
            thread_sleep(1); /* so that the module's thread gets that far */
    }
    atomic_fetch_sub(&running, 1);
}

static void open_often(void *arg)
{
    (void)arg;
    for (int i = 0; i < ROUNDS; i++) {
        Database *nearby = open_db(NEARBY, OPEN_READ);
        count_in(nearby);
        db_close(nearby);
    }
    atomic_fetch_sub(&running, 1);
}

static void test_threads(void)
{
    atomic_store(&running, 2);
    CHECK(thread_create("events", send_events, NULL, 8192, PRIORITY_NORMAL));
    CHECK(thread_create("opener", open_often, NULL, 8192, PRIORITY_NORMAL));
    for (int i = 0; atomic_load(&running) > 0; i++) {
        Error e = i % 3 == 2 ? forget(1 + (unsigned)i % 4) : add(1 + (unsigned)i % 4);
        CHECK(e == OK || e == ERROR_NOT_FOUND || e == ERROR_IN_USE || e == ERROR_BAD_REQUEST);
        count_in(paired);
    }
    for (unsigned i = 1; i <= 4; i++)
        forget(i);
    WAIT_SOON(radio_has(0) && !is_pairing() && !is_searching() && saved_count() == 0);
    CHECK(radio_has(0) && !is_pairing() && !is_searching() && saved_count() == 0 && count_in(paired) == 0);
    CHECK(ended > 0);
}

/* The one that couldn't be read at the start isn't lost by the first save. */
static void test_unreadable(void)
{
    CHECK(count_in(paired) == 0 && logged("the list of what is paired can't be read: ") == 1);
    lock(&nvram_lock);
    read_error = OK;
    unlock(&nvram_lock);
    pair_well(1);
    WAIT_SOON(radio_has(2) && saved_count() == 2);
    CHECK(radio_has(2) && saved_count() == 2 && state_is(5, "away") && text_is(paired, key(5, "name"), "old"));
    lock(&radio_lock);
    CHECK(radio.list[0].peer.address.bytes[5] == 5 && radio.list[1].peer.address.bytes[5] == 1);
    unlock(&radio_lock);
}

/* One pairing, as doc/internals/bluetooth.md says. */
static void fill_nvram(void)
{
    static const uint8_t start[] = { 1, 1, 0xc0, 0, 0, 0, 0, 5, 1, 0xc0, 0, 0, 0, 0, 5, 1, 'o', 'l', 'd' };

    memset(stored, 0, NVRAM_VALUE_MAX);
    memcpy(stored, start, sizeof start);
    stored_size = 2 + 65;
    read_error = ERROR_NVRAM_FULL; /* any but those that restart the driver */
}

static bool is_there(void)
{
    Database *db = NULL;
    Error e = db_open(PAIRED, OPEN_READ, &db, NULL, 0);

    if (db)
        db_abandon(db);
    return e == OK;
}

void kernel_main(void)
{
    static Driver *all[] = { &radio_driver.common, &nvram_fake.common, NULL };
    bool unreadable = strcmp(test_argument, "unreadable") == 0;

    lock_init(&radio_lock);
    lock_init(&nvram_lock);
    stored = mem_alloc(NVRAM_VALUE_MAX);
    CHECK(stored != NULL);
    if (unreadable)
        fill_nvram();
    resolver_init();
    modules_init();
    drivers_start(all);
    fs_start();
    settings_start();
    WAIT_SOON(is_there() && radio_has(0));
    paired = open_db(PAIRED, OPEN_WRITE);

    if (unreadable) {
        test_unreadable();
    } else {
        test_search();
        test_found();
        test_many_found();
        test_refused();
        test_number();
        test_close();
        test_failing();
        test_given_up();
        test_connected_before();
        test_again();
        test_limits();
        test_threads();
    }
    lock(&radio_lock);
    CHECK(radio.mistakes == 0);
    unlock(&radio_lock);
    db_abandon(paired);
    log_stack("bluetooth");
    drivers_stop();
    test_end();
}
