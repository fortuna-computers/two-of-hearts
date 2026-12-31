/* /dev/bluetooth: searching and pairing, with a fake radio that does what the test says. With the argument
 * "unreadable", the NVRAM has a pairing that can't be read at the start. */
#include "bluetooth-radio.h"

#include "bluetooth/internal.h"
#include "bluetooth/nearby.h"
#include "bluetooth/pairing.h"
#include "build/tests.h"

#define SECOND_US 1000000
#define ROUNDS 300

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

void kernel_main(void)
{
    bool unreadable = strcmp(test_argument, "unreadable") == 0;

    init_fakes();
    if (unreadable)
        fill_nvram();
    has_keyboard = true; /* or else the start without one would search and pair too */
    start_bluetooth();
    WAIT_SOON(radio_has(0));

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
