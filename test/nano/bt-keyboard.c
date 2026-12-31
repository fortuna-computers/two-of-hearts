/* The driver bt_keyboard. Without an argument it needs no keyboard: the restart of each driver below it, and of
 * itself. bt-keyboard:type says what to do with a real one, step by step, in kshell. This test is the module
 * bluetooth, and keeps the pairing only in memory. */
#include <inttypes.h>
#include <stdarg.h>

#include "bt.h"
#include "build/tests.h"
#include "c6.h"
#include "esp_heap_caps.h"
#include "input/input.h"
#include "kernel.h"
#include "kshell.h"
#include "log.h"
#include "nano.h"
#include "process.h"
#include "resolver.h"
#include "test.h"

#define COMES_MS 20000
#define PERSON_MS (120 * 1000)
#define MORE_KEYBOARDS_MS 3000 /* after the first one: the strongest is taken */
#define TYPING_MS (60 * 1000)
#define LONG_S 300
#define ROUNDS 2
#define MEMORY_SLACK 1024

static Driver *const list[] = { &c6_driver, &bt_driver.common, &bt_keyboard_driver.common, NULL };

/* ---- The module bluetooth ---- */

static _Atomic(Device *) current;
static atomic_bool connected, seen;
static atomic_int results;
static Lock seen_lock; /* covers these three */
static BluetoothPeer strongest;
static Error result;
static BluetoothPairing paired;

static void added_event(Device *d)
{
    atomic_store(&current, d);
}

static void removed_event(Device *d, bool restarting)
{
    (void)d, (void)restarting;
    atomic_store(&current, NULL);
    atomic_store(&connected, false);
}

static void nearby_event(Device *d, const BluetoothPeer *peer)
{
    (void)d;
    if (peer->kind != BLUETOOTH_KEYBOARD)
        return;
    lock(&seen_lock);
    if (!atomic_load(&seen) || bt_same_address(&peer->address, &strongest.address) ||
        peer->signal > strongest.signal)
        strongest = *peer;
    atomic_store(&seen, true);
    unlock(&seen_lock);
}

static void search_ended_event(Device *d)
{
    (void)d;
}

static void type_number_event(Device *d, uint32_t number)
{
    (void)d;
    log_info("test", ">>> Type %06" PRIu32 " on it, then Enter", number);
}

static void paired_event(Device *d, Error e, const BluetoothPairing *pairing)
{
    (void)d;
    lock(&seen_lock);
    result = e;
    if (pairing)
        paired = *pairing;
    unlock(&seen_lock);
    atomic_fetch_add(&results, 1);
}

static void connected_event(Device *d, const BluetoothAddress *address, bool is)
{
    (void)d, (void)address;
    atomic_store(&connected, is);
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
#define WAIT_FOR(condition, limit_ms)                       \
    ({                                                      \
        uint64_t start_ = time_now_us();                    \
        while (!(condition) && since_ms(start_) < limit_ms) \
            thread_sleep(5);                                \
        CHECK(condition);                                   \
        since_ms(start_);                                   \
    })

static bool radio_is_on(void)
{
    PartValue value;
    ValueData data;
    char now[VALUE_TEXT_SIZE];

    if (!part_value_find(&bt_driver.common.part, "radio", &value) || part_value_read(&value, &data) != OK)
        return false;
    value_to_text(value.row, &data, now, sizeof now);
    return strcmp(now, "on") == 0;
}

/* With the radio on. */
static Device *wait_device(void)
{
    WAIT_FOR(atomic_load(&current), COMES_MS);
    Device *d = atomic_load(&current);
    if (!d)
        test_end();
    CHECK(bluetooth_set_on(d, true) == OK);
    WAIT_FOR(radio_is_on(), COMES_MS);
    return d;
}

/* A USB keyboard may be there too. */
static bool keyboard_is_there(void)
{
    return bt_keyboard_driver.common.state.devices;
}

static bool works(const Driver *d)
{
    return d->part.status.phase == PART_WORKING;
}

static size_t free_memory(void)
{
    thread_sleep(200); /* the threads that ended give their memory back */
    threads_free_ended();
    return heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
}

/* ---- Without a keyboard ---- */

static void test_restarts(void)
{
    size_t first = 0;

    for (int round = 0; round < ROUNDS; round++)
        for (int i = 0; list[i]; i++) {
            uint64_t start_us = time_now_us();
            CHECK(driver_restart(list[i]) == OK);
            unsigned took_ms = since_ms(start_us);
            wait_device();
            CHECK(works(&bt_driver.common) && works(&bt_keyboard_driver.common));
            size_t now = free_memory();
            log_info("test", "%s: restarted in %u ms, radio on after %u; %u bytes free", list[i]->part.name, took_ms,
                     since_ms(start_us), (unsigned)now);
            if (first == 0)
                first = now;
            CHECK(now + MEMORY_SLACK >= first);
        }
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

static void pair_keyboard(void)
{
    Device *d = wait_device();
    size_t before = free_memory();

    say("Put the keyboard in PAIRING MODE, close to the board");
    CHECK(bluetooth_search(d, PERSON_MS / 1000) == OK);
    WAIT_FOR(atomic_load(&seen), PERSON_MS);
    if (!atomic_load(&seen))
        test_end();
    thread_sleep(MORE_KEYBOARDS_MS);
    CHECK(bluetooth_stop_search(d) == OK);
    lock(&seen_lock);
    BluetoothPeer peer = strongest;
    unlock(&seen_lock);
    CHECK(bluetooth_pair(d, &peer.address, false) == OK);
    WAIT_FOR(atomic_load(&results) > 0, 60000);
    lock(&seen_lock);
    Error e = result;
    unlock(&seen_lock);
    CHECK(e == OK);
    if (e != OK)
        test_end();
    CHECK(bluetooth_set_paired(d, &paired, 1) == OK);
    WAIT_FOR(keyboard_is_there(), COMES_MS);
    say("Paired with \"%s\". Free internal memory: %u bytes before, %u now", peer.name, (unsigned)before,
        (unsigned)free_memory());
}

static void wait_back(const char *what)
{
    WAIT_FOR(atomic_load(&connected), PERSON_MS);
    unsigned ms = WAIT_FOR(keyboard_is_there(), COMES_MS);
    say("%s: it is back, and could type %u ms after it connected", what, ms);
}

static void test_typing(void)
{
    say("1 of 5: kshell is open. For a minute type letters, Shift, arrows; hold a key, which must repeat");
    say("Press Caps Lock: its light must follow, and the letters be capitals");
    kshell_ask();
    thread_sleep(TYPING_MS);
}

static void test_off_and_on(void)
{
    say("2 of 5: hold a letter, and switch the keyboard OFF while it repeats");
    WAIT_FOR(!atomic_load(&connected), PERSON_MS);
    WAIT_FOR(!keyboard_is_there(), 1000);
    say("It is gone: the letter must no longer repeat. Switch it ON, and press a key");
    wait_back("Switched on");
    say("Type something: it must appear. You have 15 s");
    thread_sleep(15000);
}

static void test_restarts_typing(void)
{
    for (int i = 2; i >= 0; i--) {
        say("3 of 5: now %s is restarted. Go on pressing keys", list[i]->part.name);
        CHECK(driver_restart(list[i]) == OK);
        if (list[i] != &bt_keyboard_driver.common)
            CHECK(bluetooth_set_paired(wait_device(), &paired, 1) == OK);
        wait_back(list[i]->part.name);
        say("Type something: it must appear. You have 15 s");
        thread_sleep(15000);
    }
}

static void test_long(void)
{
    Device *d = atomic_load(&current);

    say("4 of 5: type for %d minutes: no letter may be lost, or late. A USB keyboard may type too", LONG_S / 60);
    thread_sleep(LONG_S * 1000 / 2);
    CHECK(bluetooth_search(d, LONG_S / 2) == OK);
    say("Half of it is over. From now on a search runs too: go on");
    thread_sleep(LONG_S * 1000 / 2);
    CHECK(atomic_load(&connected));
}

static void test_by_hand(void)
{
    pair_keyboard();
    test_typing();
    test_off_and_on();
    test_restarts_typing();
    test_long();
    say("5 of 5: free internal memory: %u bytes. The end", (unsigned)free_memory());
}

void kernel_main(void)
{
    bool by_hand = strcmp(test_argument, "type") == 0;

    lock_init(&seen_lock);
    events_register(&events.common);
    if (by_hand) {
        resolver_init(); /* as in kshell.c */
        processes_init();
        input_module_init(); /* it has the layout, without which kshell crashes at the first key */
    }
    drivers_start(by_hand ? platform_drivers : list);
    wait_device();
    if (by_hand) {
        kshell_init();
        test_by_hand();
    } else {
        test_restarts();
    }
    drivers_stop();
    test_end();
}
