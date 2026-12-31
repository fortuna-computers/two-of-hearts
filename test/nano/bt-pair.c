/* The driver bt with paired peers. Without an argument it needs nobody: wrong requests, and invented peers,
 * which never come. bt-pair:keyboard says what to do with a Bluetooth keyboard, step by step, and bt-pair:number is for
 * one that can type the number. This test is the module, and keeps the pairing only in memory. */
#include <stdarg.h>

#include "bt.h"
#include "build/tests.h"
#include "c6.h"
#include "esp_heap_caps.h"
#include "host/ble_store.h"
#include "log.h"
#include "nano.h"
#include "test.h"

#define COMES_MS 10000
#define PERSON_MS (120 * 1000)
#define NEVER_MS 5000
#define MORE_KEYBOARDS_MS 3000 /* after the first one: the strongest is taken */
#define MEMORY_SLACK 1024

static Driver *const list[] = { &c6_driver, &bt_driver.common, NULL };

/* ---- The module ---- */

static _Atomic(Device *) current;
static atomic_int added, ended, results, connected; /* connected: now */
static Lock seen_lock; /* covers these four */
static BluetoothPeer keyboard;
static bool keyboard_seen;
static Error result;
static BluetoothPairing paired;

static void added_event(Device *d)
{
    atomic_store(&current, d);
    atomic_fetch_add(&added, 1);
}

static void removed_event(Device *d, bool restarting)
{
    (void)d, (void)restarting;
    atomic_store(&current, NULL);
    atomic_store(&connected, 0);
}

static void nearby_event(Device *d, const BluetoothPeer *peer)
{
    (void)d;
    if (peer->kind != BLUETOOTH_KEYBOARD)
        return;
    lock(&seen_lock);
    if (!keyboard_seen || bt_same_address(&peer->address, &keyboard.address) || peer->signal > keyboard.signal)
        keyboard = *peer;
    keyboard_seen = true;
    unlock(&seen_lock);
}

static void search_ended_event(Device *d)
{
    (void)d;
    atomic_fetch_add(&ended, 1);
}

static void type_number_event(Device *d, uint32_t number)
{
    (void)d;
    log_info("test", ">>> the number is %06u", (unsigned)number);
}

static void paired_event(Device *d, Error error, const BluetoothPairing *pairing)
{
    (void)d;
    lock(&seen_lock);
    result = error;
    if (pairing)
        paired = *pairing;
    unlock(&seen_lock);
    atomic_fetch_add(&results, 1);
}

static void connected_event(Device *d, const BluetoothAddress *address, bool is)
{
    (void)d, (void)address;
    atomic_fetch_add(&connected, is ? 1 : -1);
}

static BluetoothEvents events = {
    .common = { "bluetooth", added_event, removed_event },
    .nearby_event = nearby_event,
    .search_ended_event = search_ended_event,
    .type_number_event = type_number_event,
    .paired_event = paired_event,
    .connected_event = connected_event,
};

/* ---- Helpers ---- */

static unsigned since_ms(uint64_t start_us)
{
    return (unsigned)((time_now_us() - start_us) / 1000);
}

/* Returns how long it took. */
#define WAIT_FOR(condition, limit_ms)                      \
    ({                                                     \
        uint64_t start_ = time_now_us();                   \
        while (!(condition) && since_ms(start_) < limit_ms) \
            thread_sleep(5);                               \
        CHECK(condition);                                  \
        since_ms(start_);                                  \
    })

static bool part_says(const char *name, const char *text)
{
    PartValue value;
    ValueData data;
    char now[VALUE_TEXT_SIZE];

    if (!part_value_find(&bt_driver.common.part, name, &value) || part_value_read(&value, &data) != OK)
        return false;
    value_to_text(value.row, &data, now, sizeof now);
    return strcmp(now, text) == 0;
}

static Device *wait_device(void)
{
    WAIT_FOR(atomic_load(&current), COMES_MS);
    Device *d = atomic_load(&current);
    if (!d)
        test_end();
    return d;
}

static void turn_on(Device *d)
{
    CHECK(bluetooth_set_on(d, true) == OK);
    WAIT_FOR(part_says("radio", "on"), COMES_MS);
}

static void turn_off(Device *d)
{
    CHECK(bluetooth_set_on(d, false) == OK);
    WAIT_FOR(part_says("radio", "off"), COMES_MS);
}

static size_t free_memory(void)
{
    thread_sleep(200); /* the threads that ended give their memory back */
    threads_free_ended();
    return heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
}

/* ---- Without a keyboard ---- */

/* As bt-link.c packs them. NimBLE and the C6 take them, though nothing has them. Those with an even number
 * have no key of ours, as when the peer asked for none. */
static BluetoothPairing invent(int number)
{
    struct ble_store_value_sec keys;
    BluetoothPairing p = { .peer = { .address = { .bytes = { 0xC2, 0, 0, 0, 0, (uint8_t)number }, .random = true },
                                     .kind = BLUETOOTH_KEYBOARD } };

    snprintf(p.peer.name, sizeof p.peer.name, "Invented %d", number);
    memset(&keys, 0, sizeof keys);
    keys.peer_addr.type = BLE_ADDR_RANDOM;
    for (int i = 0; i < 6; i++)
        keys.peer_addr.val[i] = p.peer.address.bytes[5 - i];
    keys.key_size = 16;
    random_bytes(keys.ltk, sizeof keys.ltk);
    random_bytes(keys.irk, sizeof keys.irk);
    keys.ltk_present = keys.irk_present = keys.sc = 1;
    p.keys[0] = 1;
    memcpy(p.keys + 1, &keys, sizeof keys);
    if (number % 2 == 0) {
        ble_addr_t address = keys.peer_addr;
        memset(&keys, 0, sizeof keys);
        keys.peer_addr = address;
    }
    memcpy(p.keys + 1 + sizeof keys, &keys, sizeof keys);
    p.keys_size = 1 + 2 * sizeof keys;
    CHECK(bt_link_keys_good(&p));
    return p;
}

static BluetoothPairing invented[BT_PAIRED_MAX + 1];

static void test_wrong_requests(Device *d)
{
    BluetoothAddress nobody = { .bytes = { 1, 2, 3, 4, 5, 6 } };

    CHECK(bluetooth_pair(d, &nobody, false) == ERROR_BAD_REQUEST);
    CHECK(bluetooth_stop_pairing(d) == ERROR_BAD_REQUEST);
    CHECK(bluetooth_set_paired(d, NULL, 1) == ERROR_BAD_REQUEST);
    CHECK(bluetooth_set_paired(d, invented, BT_PAIRED_MAX + 1) == ERROR_NO_MEMORY);
    turn_on(d);
    CHECK(bluetooth_pair(d, &nobody, false) == ERROR_BAD_REQUEST);
    CHECK(bluetooth_stop_pairing(d) == OK);

    BluetoothPairing bad = invented[0];
    struct ble_store_value_sec theirs;
    memcpy(&theirs, bad.keys + 1, sizeof theirs);
    theirs.ltk_present = 0;
    memcpy(bad.keys + 1, &theirs, sizeof theirs);
    CHECK(!bt_link_keys_good(&bad)); /* nothing to encrypt with */

    bad = invented[0];
    bad.keys[0]++;
    CHECK(bluetooth_set_paired(d, &bad, 1) == OK);
    thread_sleep(200);
    CHECK(part_says("doing", "nothing"));
}

static void test_waiting(Device *d)
{
    /* Fewer and more, with the same and other keys. */
    static const unsigned counts[] = { 1, BT_PAIRED_MAX, 3, 0, BT_PAIRED_MAX };
    for (size_t i = 0; i < sizeof counts / sizeof counts[0]; i++) {
        BluetoothAddress present[BT_PAIRED_MAX];

        CHECK(bluetooth_set_paired(d, invented, counts[i]) == OK);
        thread_sleep(100); /* or it still says what it did before */
        WAIT_FOR(part_says("doing", counts[i] ? "waiting for paired peers" : "nothing"), COMES_MS);
        CHECK(bt_link_keys_list(present) == counts[i]);
        invented[0] = invent(1);
    }

    int before = atomic_load(&ended);
    CHECK(bluetooth_search(d, 1) == OK);
    WAIT_FOR(part_says("doing", "searching"), COMES_MS);
    unsigned took_ms = WAIT_FOR(atomic_load(&ended) > before, COMES_MS);
    WAIT_FOR(part_says("doing", "waiting for paired peers"), COMES_MS);
    log_info("test", "a search of 1 s during the wait took %u ms", took_ms);
    CHECK(took_ms < 1500);
}

static void test_off_and_restart(Device *d)
{
    size_t first = 0;

    for (int round = 0; round < 3; round++) {
        turn_off(d);
        size_t now = free_memory();
        first = round ? first : now;
        CHECK(now + MEMORY_SLACK >= first);
        turn_on(d);
        WAIT_FOR(part_says("doing", "waiting for paired peers"), COMES_MS);
    }
    CHECK(driver_restart(&bt_driver.common) == OK);
    d = wait_device();
    turn_on(d);
    thread_sleep(200);
    CHECK(part_says("doing", "nothing")); /* it forgot the list */
    CHECK(bluetooth_set_paired(d, invented, 2) == OK);
    WAIT_FOR(part_says("doing", "waiting for paired peers"), COMES_MS);
}

/* ---- With a keyboard, and a person ---- */

__attribute__((format(printf, 1, 2))) static void say(const char *format, ...)
{
    char text[160];
    va_list arguments;

    va_start(arguments, format);
    vsnprintf(text, sizeof text, format, arguments);
    va_end(arguments);
    log_info("test", ">>> %s", text);
}

static bool look_seen(void)
{
    lock(&seen_lock);
    bool seen = keyboard_seen;
    unlock(&seen_lock);
    return seen;
}

static void find_keyboard(Device *d)
{
    lock(&seen_lock);
    keyboard_seen = false;
    unlock(&seen_lock);
    say("Put the keyboard in PAIRING MODE, close to the board");
    CHECK(bluetooth_search(d, PERSON_MS / 1000) == OK);
    WAIT_FOR(look_seen(), PERSON_MS);
    thread_sleep(MORE_KEYBOARDS_MS);
    CHECK(bluetooth_stop_search(d) == OK);
    if (!look_seen())
        test_end();
    say("Found \"%s\", %d dBm", keyboard.name, keyboard.signal);
}

static Error try_pair(Device *d, bool number_required)
{
    int before = atomic_load(&results);
    uint64_t start_us = time_now_us();

    CHECK(bluetooth_pair(d, &keyboard.address, number_required) == OK);
    WAIT_FOR(atomic_load(&results) > before, 60000);
    lock(&seen_lock);
    Error e = result;
    unlock(&seen_lock);
    say("Pairing ended after %u ms: %s", since_ms(start_us), error_text(e));
    return e;
}

static void wait_connected(bool is, const char *what)
{
    unsigned ms = WAIT_FOR((atomic_load(&connected) == 1) == is, PERSON_MS);

    say("%s: %s, after %u ms", what, (atomic_load(&connected) == 1) == is ? "good" : "FAILED", ms);
}

/* Without good keys it never comes back, so nobody needs to wait for that. */
static void look_at_keys(void)
{
    struct ble_store_value_sec half[2];

    memcpy(half, paired.keys + 1, sizeof half);
    for (int i = 0; i < 2; i++)
        log_info("test", "%s keys: long-term %d, identity %d, signature %d, Secure Connections %d",
                 i == 0 ? "its" : "our", half[i].ltk_present, half[i].irk_present, half[i].csrk_present, half[i].sc);
    CHECK(bt_link_keys_good(&paired));
    if (!bt_link_keys_good(&paired))
        test_end();
}

static void keep(Device *d)
{
    CHECK(bluetooth_set_paired(d, &paired, 1) == OK);
}

static void test_pair_keyboard(Device *d)
{
    say("1 of 5: pairing");
    find_keyboard(d);
    CHECK(try_pair(d, true) == ERROR_BLUETOOTH_NO_NUMBER);
    CHECK(atomic_load(&connected) == 0);
    bool again = try_pair(d, false) == OK;
    say("Right after an undone pairing it %s", again ? "pairs again by itself" : "needs pairing mode again");
    if (!again) {
        find_keyboard(d);
        CHECK(try_pair(d, false) == OK);
    }
    CHECK(atomic_load(&connected) == 1);
    look_at_keys();
    keep(d);
}

static void test_pair_number(Device *d)
{
    find_keyboard(d);
    say("Type a WRONG number on it, then Enter");
    CHECK(try_pair(d, true) == ERROR_BLUETOOTH_NOT_PAIRED);
    find_keyboard(d);
    say("Type the RIGHT number on it, then Enter");
    CHECK(try_pair(d, true) == OK);
    keep(d);
    wait_connected(true, "Connected");
}

static void test_back(Device *d)
{
    say("2 of 5: coming back. Switch the keyboard OFF");
    wait_connected(false, "Gone");
    say("Switch it ON, and press a key");
    wait_connected(true, "Back");

    say("Now the radio goes off and on. Press keys until it says that it is back");
    turn_off(d);
    CHECK(atomic_load(&connected) == 0);
    turn_on(d);
    wait_connected(true, "Back after radio off and on");

    Driver *const drivers[] = { &bt_driver.common, &c6_driver };
    for (int i = 0; i < 2; i++) {
        say("Now %s is restarted. Go on pressing keys", drivers[i]->part.name);
        CHECK(driver_restart(drivers[i]) == OK);
        d = wait_device();
        keep(d);
        turn_on(d);
        wait_connected(true, "Back after the restart");
    }
}

static void test_back_in_search(void)
{
    Device *d = wait_device();
    int before = atomic_load(&ended);

    say("3 of 5: a search. Switch the keyboard OFF");
    wait_connected(false, "Gone");
    CHECK(bluetooth_search(d, 40) == OK);
    uint64_t start_us = time_now_us();
    say("A search of 40 s is running. Switch it ON, and press a key");
    WAIT_FOR(atomic_load(&connected) == 1, 38000);
    say("Back after %u ms, during the search. Now wait for the end of the search", since_ms(start_us));
    WAIT_FOR(atomic_load(&ended) > before, 45000);
    unsigned ms = since_ms(start_us);
    say("The search of 40 s took %u ms", ms);
    CHECK(ms >= 39000 && ms < 42000);
}

static void test_forget(void)
{
    Device *d = wait_device();

    say("4 of 5: forgetting. Wait");
    CHECK(bluetooth_set_paired(d, NULL, 0) == OK);
    wait_connected(false, "Disconnected");
    say("Press keys on it for 5 s: it must NOT come back");
    thread_sleep(NEVER_MS);
    CHECK(atomic_load(&connected) == 0);
}

static void test_stop(void)
{
    Device *d = wait_device();

    say("5 of 5: a pairing given up");
    find_keyboard(d);
    int before = atomic_load(&results);
    CHECK(bluetooth_pair(d, &keyboard.address, false) == OK);
    thread_sleep(100);
    CHECK(bluetooth_stop_pairing(d) == OK);
    thread_sleep(NEVER_MS);
    CHECK(atomic_load(&results) == before && atomic_load(&connected) == 0);
    CHECK(part_says("doing", "nothing"));
}

void kernel_main(void)
{
    lock_init(&seen_lock);
    for (int i = 0; i <= BT_PAIRED_MAX; i++)
        invented[i] = invent(i + 1);
    events_register(&events.common);
    drivers_start(list);
    Device *d = wait_device();

    if (strcmp(test_argument, "keyboard") == 0) {
        turn_on(d);
        test_pair_keyboard(d);
        test_back(d);
        test_back_in_search();
        test_forget();
        test_stop();
        say("The end");
    } else if (strcmp(test_argument, "number") == 0) {
        turn_on(d);
        test_pair_number(d);
        say("The end");
    } else {
        test_wrong_requests(d);
        test_waiting(d);
        test_off_and_restart(d);
        CHECK(atomic_load(&connected) == 0 && atomic_load(&results) == 0);
    }
    drivers_stop();
    test_end();
}
