/* The driver bt: the radio on and off, without losing memory, and searches, which end as they
 * should also when they begin early or a restart comes. Passes with nothing around. By hand:
 * bt:watch prints what it finds in 30 s, and bt:dead holds the C6 in reset during a search. */
#include "bt.h"

#include <inttypes.h>

#include "build/tests.h"
#include "c6.h"
#include "esp_heap_caps.h"
#include "log.h"
#include "nano.h"
#include "test.h"

#define ROUNDS 3
#define COMES_US (20 * 1000 * 1000)
#define MEMORY_SLACK 1024
/* Long enough for an event that must not come: the latest would be 700 ms after a stop. */
#define NEVER_MS 1000
#define LATE_MS 300 /* the same after a search that ended by itself */
#define WATCH_S 30

static Driver *const list[] = { &c6_driver, &bt_driver.common, NULL };

/* ---- The module ---- */

static _Atomic(Device *) current;
static atomic_int added, nearby, ended, wrong;
static bool print;

static void added_event(Device *d)
{
    atomic_store(&current, d);
    atomic_fetch_add(&added, 1);
}

static void removed_event(Device *d, bool restarting)
{
    (void)restarting;
    if (d != atomic_load(&current))
        atomic_fetch_add(&wrong, 1);
    atomic_store(&current, NULL);
}

static void nearby_event(Device *d, const BluetoothPeer *p)
{
    static const char *const kinds[] = { "keyboard", "mouse", "other" };
    const uint8_t *b = p->address.bytes;

    if (d != atomic_load(&current) || p->signal > 20 || p->kind > BLUETOOTH_OTHER ||
        strnlen(p->name, sizeof p->name) == sizeof p->name)
        atomic_fetch_add(&wrong, 1);
    atomic_fetch_add(&nearby, 1);
    if (print)
        log_info("test", "%02x:%02x:%02x:%02x:%02x:%02x%s %s, %d dBm, \"%s\"", b[0], b[1], b[2],
                 b[3], b[4], b[5], p->address.random ? " random" : "", kinds[p->kind], p->signal,
                 p->name);
}

static void search_ended_event(Device *d)
{
    (void)d;
    atomic_fetch_add(&ended, 1);
}

static void type_number_event(Device *d, uint32_t number)
{
    (void)d, (void)number;
    atomic_fetch_add(&wrong, 1);
}

static void paired_event(Device *d, Error error, const BluetoothPairing *pairing)
{
    (void)d, (void)error, (void)pairing;
    atomic_fetch_add(&wrong, 1);
}

static void connected_event(Device *d, const BluetoothAddress *address, bool connected)
{
    (void)d, (void)address, (void)connected;
    atomic_fetch_add(&wrong, 1);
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
#define WAIT_FOR(condition)                                                       \
    ({                                                                            \
        uint64_t start_ = time_now_us();                                          \
        while (!(condition) && time_now_us() - start_ < COMES_US)                 \
            thread_sleep(5);                                                      \
        CHECK(condition);                                                         \
        since_ms(start_);                                                         \
    })

static bool radio_is(const char *text)
{
    PartValue value;
    ValueData data;
    char now[VALUE_TEXT_SIZE];

    if (!part_value_find(&bt_driver.common.part, "radio", &value) ||
        part_value_read(&value, &data) != OK)
        return false;
    value_to_text(value.row, &data, now, sizeof now);
    return strcmp(now, text) == 0;
}

static size_t free_memory(void)
{
    thread_sleep(200); /* the threads that ended give their memory back */
    threads_free_ended();
    return heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
}

static void sleep_ms(uint32_t ms)
{
    uint64_t start_us = time_now_us();

    while (since_ms(start_us) < ms)
        thread_sleep(10);
}

static Device *wait_device(void)
{
    WAIT_FOR(atomic_load(&current));
    Device *d = atomic_load(&current);
    if (!d)
        test_end();
    return d;
}

/* ---- The tests ---- */

static void test_off(Device *d)
{
    BluetoothAddress nobody = { 0 };
    BluetoothPairing pairing = { 0 };

    CHECK(bluetooth_search(d, 1) == ERROR_BAD_REQUEST);
    CHECK(bluetooth_stop_search(d) == ERROR_BAD_REQUEST);
    CHECK(bluetooth_set_on(d, false) == OK);
    CHECK(bluetooth_set_paired(d, NULL, 0) == OK);
    CHECK(bluetooth_set_paired(d, NULL, 1) == ERROR_BAD_REQUEST);
    CHECK(bluetooth_set_paired(d, &pairing, 1) == ERROR_NOT_SUPPORTED);
    CHECK(bluetooth_pair(d, &nobody, false) == ERROR_NOT_SUPPORTED);
}

static void test_on_and_off(Device *d)
{
    size_t before = free_memory(), first_on = 0, first_off = 0;

    for (int round = 1; round <= ROUNDS; round++) {
        uint64_t start_us = time_now_us();
        CHECK(bluetooth_set_on(d, true) == OK);
        CHECK(since_ms(start_us) < 100);
        unsigned on_ms = WAIT_FOR(radio_is("on"));
        size_t on = free_memory();

        start_us = time_now_us();
        CHECK(bluetooth_set_on(d, false) == OK);
        CHECK(since_ms(start_us) < 100);
        CHECK(bluetooth_search(d, 1) == ERROR_BAD_REQUEST);
        unsigned off_ms = WAIT_FOR(radio_is("off"));
        size_t off = free_memory();

        log_info("test", "%d: on in %u ms, using %d bytes; off in %u ms, %d bytes less than before",
                 round, on_ms, (int)(before - on), off_ms, (int)(before - off));
        if (round == 1) {
            first_on = on;
            first_off = off;
        }
        CHECK(on + MEMORY_SLACK >= first_on && off + MEMORY_SLACK >= first_off);
    }

    /* On again while it stops, and off while it starts. */
    CHECK(bluetooth_set_on(d, true) == OK);
    WAIT_FOR(radio_is("on"));
    CHECK(bluetooth_set_on(d, false) == OK);
    WAIT_FOR(!radio_is("on"));
    CHECK(bluetooth_set_on(d, true) == OK);
    WAIT_FOR(radio_is("starting"));
    CHECK(bluetooth_set_on(d, false) == OK);
    WAIT_FOR(radio_is("off"));
}

static void test_search(Device *d)
{
    /* Before the radio is ready: its time begins only then. */
    int ended_before = atomic_load(&ended);
    CHECK(bluetooth_set_on(d, true) == OK);
    CHECK(bluetooth_search(d, 0) == ERROR_BAD_REQUEST);
    CHECK(bluetooth_search(d, 1) == OK);
    CHECK(bluetooth_search(d, 1) == ERROR_BAD_REQUEST);
    WAIT_FOR(radio_is("on"));
    unsigned took_ms = WAIT_FOR(atomic_load(&ended) > ended_before);
    CHECK(took_ms >= 900 && took_ms < 1500);
    int found = atomic_load(&nearby);
    sleep_ms(LATE_MS);
    CHECK(atomic_load(&ended) == ended_before + 1 && atomic_load(&nearby) == found);
    log_info("test", "a search of 1 s took %u ms, with %d events", took_ms, found);

    /* Stopped: nothing after it. */
    CHECK(bluetooth_stop_search(d) == OK);
    CHECK(bluetooth_search(d, 1) == OK);
    sleep_ms(500);
    CHECK(bluetooth_stop_search(d) == OK);
    found = atomic_load(&nearby);
    sleep_ms(NEVER_MS);
    CHECK(atomic_load(&ended) == ended_before + 1 && atomic_load(&nearby) == found);

    /* Stopped and begun again at once: it has its whole time. */
    CHECK(bluetooth_search(d, 1) == OK);
    sleep_ms(500);
    CHECK(bluetooth_stop_search(d) == OK);
    CHECK(bluetooth_search(d, 1) == OK);
    took_ms = WAIT_FOR(atomic_load(&ended) > ended_before + 1);
    CHECK(took_ms >= 900 && took_ms < 1500);

    /* Off in the middle of one. */
    CHECK(bluetooth_search(d, 1) == OK);
    sleep_ms(300);
    CHECK(bluetooth_set_on(d, false) == OK);
    found = atomic_load(&nearby);
    sleep_ms(NEVER_MS);
    CHECK(atomic_load(&ended) == ended_before + 2 && atomic_load(&nearby) == found);
}

static void test_restart(Driver *driver)
{
    Device *d = wait_device();
    int added_before = atomic_load(&added), ended_before = atomic_load(&ended);

    CHECK(bluetooth_set_on(d, true) == OK);
    CHECK(bluetooth_search(d, 60) == OK);
    WAIT_FOR(radio_is("on"));
    sleep_ms(100);
    uint64_t start_us = time_now_us();
    CHECK(driver_restart(driver) == OK);
    unsigned restart_ms = since_ms(start_us);
    WAIT_FOR(atomic_load(&added) == added_before + 1);
    log_info("test", "restarted %s in %u ms, there again after %u", driver->part.name, restart_ms,
             since_ms(start_us));
    CHECK(radio_is("off"));

    /* It works as before. */
    d = wait_device();
    CHECK(bluetooth_search(d, 1) == ERROR_BAD_REQUEST);
    CHECK(bluetooth_set_on(d, true) == OK && bluetooth_search(d, 1) == OK);
    WAIT_FOR(atomic_load(&ended) == ended_before + 1);
}

static void watch(Device *d)
{
    print = true;
    CHECK(bluetooth_set_on(d, true) == OK && bluetooth_search(d, WATCH_S) == OK);
    uint64_t start_us = time_now_us();
    while (atomic_load(&ended) == 0 && since_ms(start_us) < (WATCH_S + 10) * 1000)
        thread_sleep(100);
    CHECK(atomic_load(&ended) == 1);
}

/* The C6 falls silent: a stop must still end, and a restart of c6 bring everything back. */
static void test_dead(Device *d)
{
    CHECK(bluetooth_set_on(d, true) == OK && bluetooth_search(d, 60) == OK);
    WAIT_FOR(radio_is("on"));
    sleep_ms(500);
    c6_hold_reset(true);
    sleep_ms(500);
    uint64_t start_us = time_now_us();
    CHECK(bluetooth_set_on(d, false) == OK);
    while (!radio_is("off") && !radio_is("stuck") && since_ms(start_us) < 60000)
        thread_sleep(5);
    log_info("test", "off after %u ms: %s", since_ms(start_us), radio_is("stuck") ? "stuck" : "good");
    c6_hold_reset(false);
    CHECK(driver_restart(&c6_driver) == OK);
    test_restart(&bt_driver.common);
}

void kernel_main(void)
{
    events_register(&events.common);
    drivers_start(list);
    CHECK(radio_is("waiting for the C6"));
    Device *d = wait_device();

    if (strcmp(test_argument, "watch") == 0) {
        watch(d);
    } else if (strcmp(test_argument, "dead") == 0) {
        test_dead(d);
    } else {
        test_off(d);
        test_on_and_off(d);
        test_search(d);
        test_restart(&bt_driver.common);
        test_restart(&c6_driver);
    }
    drivers_stop();
    CHECK(!atomic_load(&current) && atomic_load(&wrong) == 0);
    log_info("test", "%d events of peers in all", atomic_load(&nearby));
    test_end();
}
