/* The emulator's invented Bluetooth, through bluetooth.h, and the paired keyboards and mouse.
 * The test's thread is the module of all three. */
#include "devices/bluetooth.h"

#include "input-events.h"
#include "kernel.h"
#include "log.h"
#include "pc.h"

#define WAIT_MS 8000
#define MORE_THAN_A_CONNECT_MS 700
#define MORE_THAN_A_PAIRING_MS 3000
#define PEERS 4
#define NOTHING_YET (-1)

static const char *const names[PEERS] = { "Test keyboard", "Test mouse", "Test speaker",
                                         "Test simple keyboard" };
static const BluetoothKind kinds[PEERS] = { BLUETOOTH_KEYBOARD, BLUETOOTH_MOUSE,
                                            BLUETOOTH_OTHER, BLUETOOTH_KEYBOARD };
static const int8_t signals[PEERS] = { -50, -60, -70, -30 };
/* Where input-events.h says whether each one is connected. The speaker never is. */
static Device **const devices[PEERS] = { &paired_keyboard, &paired_mouse, NULL, &simple_keyboard };

/* What came from the driver. `seen_lock` covers it: the events come from its thread. */
typedef struct {
    int ended, numbers, pairings;
    int unnamed[PEERS], named[PEERS]; /* how often each was found */
    int order_errors;                 /* a name before the peer was found without it */
    uint32_t number;
    Error error;                  /* of the last paired event */
    BluetoothPairing pairing;     /* when it is OK */
    bool connected_at_event;      /* the keyboard or mouse was there, then */
} Seen;

static Lock seen_lock;
static Seen seen;
static bool seen_connected[PEERS]; /* what the connected events said */
static Device *current;

/* ---- The module of Bluetooth ---- */

static void added_event(Device *d)
{
    current = d;
}

static void removed_event(Device *d, bool restarting)
{
    (void)restarting;
    CHECK(d == current);
    current = NULL;
    lock(&seen_lock);
    memset(seen_connected, 0, sizeof seen_connected); /* a stop sends no events */
    unlock(&seen_lock);
}

static void nearby_event(Device *d, const BluetoothPeer *peer)
{
    int i = peer->address.bytes[5] - 1;

    (void)d;
    CHECK(i >= 0 && i < PEERS && !peer->address.random && peer->address.bytes[0] == 2);
    CHECK(peer->kind == kinds[i] && peer->signal == signals[i]);
    lock(&seen_lock);
    if (!peer->name[0]) {
        seen.unnamed[i]++;
    } else {
        CHECK(strcmp(peer->name, names[i]) == 0);
        if (++seen.named[i] > seen.unnamed[i])
            seen.order_errors++;
    }
    unlock(&seen_lock);
}

static void search_ended_event(Device *d)
{
    (void)d;
    lock(&seen_lock);
    seen.ended++;
    unlock(&seen_lock);
}

static void type_number_event(Device *d, uint32_t number)
{
    (void)d;
    lock(&seen_lock);
    seen.numbers++;
    seen.number = number;
    unlock(&seen_lock);
}

static void paired_event(Device *d, Error error, const BluetoothPairing *pairing)
{
    (void)d;
    CHECK((error == OK) == (pairing != NULL));
    lock(&seen_lock);
    seen.pairings++;
    seen.error = error;
    if (pairing) {
        seen.pairing = *pairing;
        seen.connected_at_event = is_there(devices[pairing->peer.address.bytes[5] - 1]);
    }
    unlock(&seen_lock);
}

static void connected_event(Device *d, const BluetoothAddress *a, bool connected)
{
    int i = a->bytes[5] - 1;

    CHECK(d == current && i >= 0 && i < PEERS && devices[i] && !a->random && a->bytes[0] == 2);
    CHECK(is_there(devices[i]) == connected);
    lock(&seen_lock);
    CHECK(seen_connected[i] != connected); /* only changes */
    seen_connected[i] = connected;
    unlock(&seen_lock);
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

static Seen now_seen(void)
{
    lock(&seen_lock);
    Seen s = seen;
    unlock(&seen_lock);
    return s;
}

static bool said_connected(int peer)
{
    lock(&seen_lock);
    bool connected = seen_connected[peer];
    unlock(&seen_lock);
    return connected;
}

static void forget(void)
{
    lock(&seen_lock);
    seen = (Seen){ .error = (Error)NOTHING_YET };
    unlock(&seen_lock);
}

static void sleep_ms(uint32_t ms)
{
    uint64_t end_us = time_now_us() + (uint64_t)ms * 1000;

    while (time_now_us() < end_us)
        thread_sleep(10);
}

static BluetoothAddress address(int peer)
{
    return (BluetoothAddress){ .bytes = { 2, 0, 0, 0, 0, (uint8_t)(peer + 1) } };
}

static Error pair_with(int peer, bool number_required)
{
    BluetoothAddress a = address(peer);

    forget();
    return bluetooth_pair(current, &a, number_required);
}

static Error pair(int peer)
{
    return pair_with(peer, false);
}

static void wait_search_end(void)
{
    uint64_t end_us = time_now_us() + WAIT_MS * 1000;

    while (now_seen().ended == 0 && time_now_us() < end_us)
        thread_sleep(10);
    CHECK(now_seen().ended == 1);
}

static Seen wait_paired(void)
{
    uint64_t end_us = time_now_us() + WAIT_MS * 1000;

    while (now_seen().pairings == 0 && time_now_us() < end_us)
        thread_sleep(10);
    CHECK(now_seen().pairings == 1);
    return now_seen();
}

/* Paired peers connect in the driver's thread, so its events are waited for under input's lock:
 * a key that arrives says that the device is there. */
static bool keyboard_arrives(void)
{
    uint64_t end_us = time_now_us() + WAIT_MS * 1000;
    bool arrived = false;

    while (!arrived && time_now_us() < end_us) {
        input_paired_key(4, true);
        input_paired_key(4, false);
        lock(&events_lock);
        arrived = strstr(events_text, "paired key 4 down\n") != NULL;
        events_text[0] = '\0';
        unlock(&events_lock);
        thread_sleep(10);
    }
    return arrived;
}

/* The event comes after the keyboard. */
static void wait_connected(int peer)
{
    uint64_t end_us = time_now_us() + WAIT_MS * 1000;

    while (!said_connected(peer) && time_now_us() < end_us)
        thread_sleep(10);
    CHECK(said_connected(peer));
}

static bool keyboard_stays_away(void)
{
    sleep_ms(MORE_THAN_A_CONNECT_MS);
    input_paired_key(4, true);
    input_paired_key(4, false);
    lock(&events_lock);
    bool away = events_text[0] == '\0';
    unlock(&events_lock);
    return away;
}

static void search_all(void)
{
    forget();
    CHECK(bluetooth_search(current, 1) == OK);
    wait_search_end();
}

static bool in_log(const char *text)
{
    static char log[64 * 1024 + 1];

    log[log_read(log, sizeof log - 1)] = '\0';
    return strstr(log, text) != NULL;
}

/* ---- The tests ---- */

static BluetoothPairing keyboard_pairing, mouse_pairing;

static void test_off(void)
{
    BluetoothAddress a = address(0);

    CHECK(strcmp(current->name, "PC Bluetooth") == 0);
    CHECK(bluetooth_search(current, 1) == ERROR_BAD_REQUEST);
    CHECK(bluetooth_stop_search(current) == ERROR_BAD_REQUEST);
    CHECK(bluetooth_pair(current, &a, false) == ERROR_BAD_REQUEST);
    CHECK(bluetooth_stop_pairing(current) == ERROR_BAD_REQUEST);
    CHECK(bluetooth_set_paired(current, NULL, 0) == OK);
    CHECK(bluetooth_set_on(current, false) == OK);
    CHECK(bluetooth_set_on(current, true) == OK);
    CHECK(bluetooth_set_on(current, true) == OK);
    CHECK(pair(0) == ERROR_BAD_REQUEST); /* never found */
}

static void test_search(void)
{
    forget();
    CHECK(bluetooth_search(current, 0) == ERROR_BAD_REQUEST);
    uint64_t start_us = time_now_us();
    CHECK(bluetooth_search(current, 1) == OK);
    CHECK(bluetooth_search(current, 1) == ERROR_BAD_REQUEST);
    wait_search_end();
    CHECK(time_now_us() - start_us >= 1000000);

    Seen s = now_seen();
    for (int i = 0; i < PEERS; i++)
        CHECK(s.unnamed[i] == 1 && s.named[i] == 1);
    CHECK(s.order_errors == 0);

    forget();
    CHECK(bluetooth_search(current, 1) == OK);
    CHECK(bluetooth_stop_search(current) == OK);
    Seen before = now_seen();
    sleep_ms(1200);
    s = now_seen();
    CHECK(memcmp(s.unnamed, before.unnamed, sizeof s.unnamed) == 0 && s.ended == 0);
    CHECK(bluetooth_stop_search(current) == OK);
}

static void test_pairing(void)
{
    static const BluetoothAddress nobody = { .bytes = { 2, 0, 0, 0, 0, 9 } };

    CHECK(bluetooth_pair(current, &nobody, false) == ERROR_BAD_REQUEST);
    CHECK(pair(0) == OK);
    CHECK(pair(1) == ERROR_BAD_REQUEST); /* one at a time */
    Seen s = wait_paired();
    CHECK(s.numbers == 1 && s.number < 1000000 && s.error == OK && s.connected_at_event);
    CHECK(strcmp(s.pairing.peer.name, names[0]) == 0 && s.pairing.keys_size > 0);
    keyboard_pairing = s.pairing;
    CHECK(keyboard_arrives());
    CHECK(pair(0) == ERROR_BAD_REQUEST); /* already connected */

    CHECK(pair(1) == OK);
    s = wait_paired();
    CHECK(s.numbers == 0 && s.error == OK && s.connected_at_event);
    mouse_pairing = s.pairing;
    input_paired_mouse_move(1, 2);
    CHECK_EVENTS("paired move 1 2\n");

    CHECK(pair(2) == OK);
    s = wait_paired();
    CHECK(s.numbers == 0 && s.error == ERROR_BLUETOOTH_NOT_PAIRED);

    /* Connected ones don't show in a search. */
    search_all();
    s = now_seen();
    CHECK(s.unnamed[0] == 0 && s.named[0] == 0 && s.unnamed[1] == 0 && s.named[1] == 0);
    CHECK(s.unnamed[2] == 1 && s.named[2] == 1);
}

static void test_the_list(void)
{
    BluetoothPairing list[17] = { keyboard_pairing, mouse_pairing };

    CHECK(bluetooth_set_paired(current, list, 17) == ERROR_NO_MEMORY);
    CHECK(bluetooth_set_paired(current, NULL, 1) == ERROR_BAD_REQUEST);
    CHECK(bluetooth_set_paired(current, list, 2) == OK);
    CHECK(is_there(&paired_keyboard) && is_there(&paired_mouse));
    CHECK(said_connected(0) && said_connected(1));

    /* Without the mouse: it is gone when the call returns. */
    CHECK(bluetooth_set_paired(current, list, 1) == OK);
    CHECK(is_there(&paired_keyboard) && !is_there(&paired_mouse));
    CHECK(said_connected(0) && !said_connected(1));
    CHECK(bluetooth_set_paired(current, list, 2) == OK);
    sleep_ms(MORE_THAN_A_CONNECT_MS);
    CHECK(is_there(&paired_keyboard) && is_there(&paired_mouse));

    /* Off disconnects, and on connects again. */
    CHECK(bluetooth_set_on(current, false) == OK);
    CHECK(!is_there(&paired_keyboard) && !is_there(&paired_mouse));
    CHECK(!said_connected(0) && !said_connected(1));
    CHECK(keyboard_stays_away());
    CHECK(bluetooth_set_on(current, true) == OK);
    CHECK(keyboard_arrives());
    wait_connected(0);
    sleep_ms(MORE_THAN_A_CONNECT_MS); /* the mouse too: the stop of the restart sends no event */

    /* A restart loses the list; given again, they connect by themselves. */
    CHECK(driver_restart(&bt_driver.common) == OK && current);
    CHECK(!is_there(&paired_keyboard) && !is_there(&paired_mouse));
    CHECK(bluetooth_set_on(current, true) == OK);
    CHECK(keyboard_stays_away());
    CHECK(bluetooth_set_paired(current, list, 1) == OK);
    CHECK(keyboard_arrives());

    BluetoothPairing changed[2] = { keyboard_pairing, mouse_pairing };
    changed[0].keys[0]++;
    changed[1].peer.address.bytes[5] = 9;
    CHECK(bluetooth_set_paired(current, NULL, 0) == OK);
    CHECK(!is_there(&paired_keyboard));
    CHECK(bluetooth_set_paired(current, changed, 2) == OK);
    CHECK(keyboard_stays_away() && !is_there(&paired_mouse));
    CHECK(in_log("wrong keys for Test keyboard"));
    CHECK(in_log("nothing has the address of \"Test mouse\""));
    CHECK(bluetooth_set_paired(current, NULL, 0) == OK);
}

static void test_stopping_and_failing(void)
{
    CHECK(bluetooth_set_on(current, false) == OK);
    CHECK(bluetooth_set_on(current, true) == OK);
    CHECK(pair(0) == ERROR_BAD_REQUEST); /* off forgot what was found */
    search_all();

    CHECK(pair(0) == OK);
    CHECK(bluetooth_stop_pairing(current) == OK);
    sleep_ms(MORE_THAN_A_PAIRING_MS);
    CHECK(now_seen().numbers == 0 && now_seen().pairings == 0 && !is_there(&paired_keyboard));
    CHECK(bluetooth_stop_pairing(current) == OK);

    CHECK(pair(0) == OK);
    uint64_t end_us = time_now_us() + WAIT_MS * 1000;
    while (now_seen().numbers == 0 && time_now_us() < end_us)
        thread_sleep(10);
    CHECK(bluetooth_stop_pairing(current) == OK);
    sleep_ms(MORE_THAN_A_PAIRING_MS);
    CHECK(now_seen().numbers == 1 && now_seen().pairings == 0 && !is_there(&paired_keyboard));

    bt_fail_next_pairing();
    CHECK(pair(1) == OK);
    CHECK(wait_paired().error == ERROR_BLUETOOTH_NOT_PAIRED);
    CHECK(!is_there(&paired_mouse));
    CHECK(pair(1) == OK);
    CHECK(wait_paired().error == OK);

    /* Off while searching and pairing: no event. */
    forget();
    CHECK(bluetooth_search(current, 1) == OK);
    BluetoothAddress a = address(0);
    CHECK(bluetooth_pair(current, &a, false) == OK);
    CHECK(bluetooth_set_on(current, false) == OK);
    Seen before = now_seen();
    sleep_ms(1200);
    Seen s = now_seen();
    CHECK(memcmp(s.unnamed, before.unnamed, sizeof s.unnamed) == 0);
    CHECK(s.ended == 0 && s.numbers == 0 && s.pairings == 0);
}

/* Needs a radio that is off, and nobody paired. */
static void test_required_number(void)
{
    static const int without_number[] = { 1, 3 };

    CHECK(bluetooth_set_on(current, true) == OK);
    search_all();
    for (int i = 0; i < 2; i++) {
        int peer = without_number[i];

        CHECK(pair_with(peer, true) == OK);
        Seen s = wait_paired();
        CHECK(s.numbers == 0 && s.error == ERROR_BLUETOOTH_NO_NUMBER);
        sleep_ms(MORE_THAN_A_CONNECT_MS);
        CHECK(!is_there(devices[peer]));

        CHECK(pair_with(peer, false) == OK);
        s = wait_paired();
        CHECK(s.numbers == 0 && s.error == OK && s.connected_at_event);
        CHECK(strcmp(s.pairing.peer.name, names[peer]) == 0);
    }

    CHECK(pair_with(0, true) == OK);
    Seen s = wait_paired();
    CHECK(s.numbers == 1 && s.error == OK && s.connected_at_event);
    CHECK(is_there(&paired_keyboard) && is_there(&simple_keyboard));

    CHECK(bluetooth_set_on(current, false) == OK);
    CHECK(!is_there(&paired_keyboard) && !is_there(&simple_keyboard) && !is_there(&paired_mouse));
}

void kernel_main(void)
{
    lock_init(&seen_lock);
    events_register(&events.common);
    input_events_start();

    test_off();
    test_search();
    test_pairing();
    test_the_list();
    test_stopping_and_failing();
    test_required_number();
    drivers_stop();
    CHECK(!current);
    test_end();
}
