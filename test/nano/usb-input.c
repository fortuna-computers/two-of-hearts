/* The drivers usb_keyboard and usb_mouse: the devices come back after each driver's restart, and
 * the lights work meanwhile. Passes also with nothing plugged in. By hand: usb-input:fault makes up
 * a failed transfer, twice, and needs a keyboard; usb-input:watch prints what the mice do for 30 s. */
#include "usb.h"

#include <stdlib.h>

#include "build/tests.h"
#include "log.h"
#include "test.h"

#define DEVICES 16
#define SETTLE_US (2 * 1000 * 1000)
#define SETTLE_LIMIT_US (15 * 1000 * 1000)
#define BACK_US (10 * 1000 * 1000)
#define LIGHTS_ROUNDS 200
#define WATCH_US (30 * 1000 * 1000)

static Driver *const list[] = { &usb_driver, &usb_keyboard_driver.common, &usb_mouse_driver.common,
                                NULL };

/* ---- A module for both types ---- */

static Lock module_lock; /* covers the devices */
static Device *devices[DEVICES];
static atomic_int added, removed, restarting_count, wrong, lights_set;
static bool print;

static bool is_keyboard(const Device *d)
{
    return d->driver == &usb_keyboard_driver.common;
}

static bool expected(Error e)
{
    return e == OK || e == ERROR_GONE;
}

static void added_event(Device *d)
{
    /* The driver's own thread may be the one that runs this. */
    if (is_keyboard(d)) {
        if (!expected(keyboard_set_lights(d, LIGHT_NUM_LOCK)))
            atomic_fetch_add(&wrong, 1);
        atomic_fetch_add(&lights_set, 1);
    }
    lock(&module_lock);
    int i = 0;
    while (i < DEVICES && devices[i])
        i++;
    if (i < DEVICES)
        devices[i] = d;
    unlock(&module_lock);
    atomic_fetch_add(&added, 1);
}

static void removed_event(Device *d, bool restarting)
{
    lock(&module_lock);
    int i = 0;
    while (i < DEVICES && devices[i] != d)
        i++;
    if (i < DEVICES)
        devices[i] = NULL;
    else
        atomic_fetch_add(&wrong, 1);
    unlock(&module_lock);
    atomic_fetch_add(&removed, 1);
    if (restarting)
        atomic_fetch_add(&restarting_count, 1);
}

static void key_event(Device *d, uint16_t key, bool pressed)
{
    if (print)
        log_info("test", "%s: key %u %s", d->name, key, pressed ? "down" : "up");
}

static void move_event(Device *d, int x, int y)
{
    if (print)
        log_info("test", "%s: moved %d %d", d->name, x, y);
}

static void button_event(Device *d, unsigned button, bool pressed)
{
    if (print)
        log_info("test", "%s: button %u %s", d->name, button, pressed ? "down" : "up");
}

static void wheel_event(Device *d, int steps)
{
    if (print)
        log_info("test", "%s: wheel %d", d->name, steps);
}

static KeyboardEvents keyboard_events = {
    .common = { "keyboard", added_event, removed_event },
    .key_event = key_event,
};
static MouseEvents mouse_events = {
    .common = { "mouse", added_event, removed_event },
    .move_event = move_event,
    .button_event = button_event,
    .wheel_event = wheel_event,
};

/* ---- Helpers ---- */

/* The devices there are, as "DRIVER: NAME", in alphabetical order. */
typedef struct {
    char texts[DEVICES][80];
    int count;
} Names;

static int compare(const void *a, const void *b)
{
    return strcmp(a, b);
}

static void read_names(Names *n)
{
    memset(n, 0, sizeof *n);
    lock(&module_lock);
    for (int i = 0; i < DEVICES; i++)
        if (devices[i])
            snprintf(n->texts[n->count++], sizeof n->texts[0], "%s: %s",
                     devices[i]->driver->part.name, devices[i]->name);
    unlock(&module_lock);
    qsort(n->texts, (size_t)n->count, sizeof n->texts[0], compare);
}

static bool same(const Names *a, const Names *b)
{
    return memcmp(a, b, sizeof *a) == 0;
}

/* Until nothing has changed for a while. */
static void wait_settled(Names *n)
{
    static Names now;
    uint64_t start_us = time_now_us(), changed_us = start_us;

    read_names(n);
    while (time_now_us() - changed_us < SETTLE_US && time_now_us() - start_us < SETTLE_LIMIT_US) {
        thread_sleep(20);
        read_names(&now);
        if (!same(&now, n)) {
            *n = now;
            changed_us = time_now_us();
        }
    }
}

static bool wait_back(const Names *wanted)
{
    static Names now;
    uint64_t start_us = time_now_us();

    do {
        thread_sleep(5);
        read_names(&now);
    } while (!same(&now, wanted) && time_now_us() - start_us < BACK_US);
    return same(&now, wanted);
}

/* Of the keyboard `index`; ERROR_NOT_FOUND after the last one. */
static Error set_lights(int index, unsigned lights)
{
    Device *d = NULL;
    Error e = ERROR_NOT_FOUND;

    lock(&module_lock);
    for (int i = 0; i < DEVICES && !d; i++)
        if (devices[i] && is_keyboard(devices[i]) && index-- == 0)
            d = devices[i];
    if (d)
        e = device_begin(d);
    unlock(&module_lock);
    if (d && e == OK) {
        e = keyboard_set_lights(d, lights);
        device_end(d);
    }
    return e;
}

/* ---- The tests ---- */

static void test_restart(Driver *driver, const Names *first)
{
    int removed_before = atomic_load(&removed), restarting_before = atomic_load(&restarting_count);
    uint64_t start_us = time_now_us();

    CHECK(driver_restart(driver) == OK);
    unsigned took_ms = (unsigned)((time_now_us() - start_us) / 1000);
    CHECK(wait_back(first));
    CHECK(atomic_load(&removed) - removed_before == atomic_load(&restarting_count) - restarting_before);
    if (driver == &usb_driver)
        CHECK(atomic_load(&removed) - removed_before == first->count);
    log_info("test", "%s: restarted in %u ms, all back after %u", driver->part.name, took_ms,
             (unsigned)((time_now_us() - start_us) / 1000));
    for (int i = 0;; i++) {
        Error e = set_lights(i, LIGHT_CAPS_LOCK);
        if (e == ERROR_NOT_FOUND)
            break;
        CHECK(e == OK);
        CHECK(set_lights(i, 0) == OK);
    }
}

static atomic_bool restart_done;

static void restart_usb(void *unused)
{
    (void)unused;
    thread_sleep(300);
    CHECK(driver_restart(&usb_driver) == OK);
    atomic_store(&restart_done, true);
}

static void test_lights(const Names *first)
{
    int ok = 0, gone = 0, other = 0;
    uint64_t slowest_us = 0;

    atomic_store(&restart_done, false);
    CHECK(thread_create("restarter", restart_usb, NULL, 4096, PRIORITY_NORMAL));
    for (int i = 0; i < LIGHTS_ROUNDS || !atomic_load(&restart_done); i++) {
        uint64_t start_us = time_now_us();
        Error e = set_lights(0, i % 2 ? 0 : LIGHT_CAPS_LOCK);
        uint64_t took_us = time_now_us() - start_us;

        slowest_us = took_us > slowest_us ? took_us : slowest_us;
        ok += e == OK;
        gone += e == ERROR_GONE || e == ERROR_NOT_FOUND;
        if (!expected(e) && e != ERROR_NOT_FOUND) {
            other++;
            log_error("test", "the lights: %s", error_text(e));
        }
        if (e != OK)
            thread_sleep(5);
    }
    CHECK(other == 0);
    CHECK(wait_back(first));
    log_info("test", "lights: %d set, %d gone, the slowest took %u ms", ok, gone,
             (unsigned)(slowest_us / 1000));
}

static unsigned restarts(const Driver *d)
{
    return d->part.counts.restarts;
}

/* The first fault restarts usb_keyboard, the second usb. */
static void test_fault(const Names *first)
{
    for (int round = 0; round < 2; round++) {
        unsigned above = restarts(&usb_keyboard_driver.common), below = restarts(&usb_driver);
        Device *d = NULL;

        lock(&module_lock);
        for (int i = 0; i < DEVICES; i++)
            if (devices[i] && is_keyboard(devices[i]))
                d = devices[i];
        UsbInterface interface = d ? (UsbInterface)(uintptr_t)d->driver_data : 0;
        unlock(&module_lock);
        CHECK(interface != 0);
        if (interface == 0)
            return;
        usb_make_fault(interface);
        WAIT_SOON(restarts(&usb_keyboard_driver.common) > above);
        CHECK(restarts(&usb_keyboard_driver.common) == above + 1);
        thread_sleep(3000);
        CHECK(restarts(&usb_driver) == below + (unsigned)round);
        CHECK(wait_back(first));
    }
}

static void watch(void)
{
    uint64_t start_us = time_now_us();

    log_info("test", "for 30 s: move the mouse, press its buttons, turn its wheel");
    print = true;
    while (time_now_us() - start_us < WATCH_US)
        thread_sleep(100);
    print = false;
}

void kernel_main(void)
{
    static Names first;

    lock_init(&module_lock);
    events_register(&keyboard_events.common);
    events_register(&mouse_events.common);
    drivers_start(list);
    wait_settled(&first);
    log_info("test", "%u devices on the port, with the hubs", atomic_load(&usb_devices));
    for (int i = 0; i < first.count; i++)
        log_info("test", "%s", first.texts[i]);

    if (strcmp(test_argument, "watch") == 0) {
        watch();
    } else if (strcmp(test_argument, "fault") == 0) {
        test_fault(&first);
    } else {
        test_restart(&usb_keyboard_driver.common, &first);
        test_restart(&usb_mouse_driver.common, &first);
        test_restart(&usb_driver, &first);
        test_lights(&first);
    }

    CHECK(atomic_load(&wrong) == 0);
    drivers_stop();
    CHECK(atomic_load(&added) == atomic_load(&removed));
    test_end();
}
