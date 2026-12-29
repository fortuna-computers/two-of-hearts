/* The driver bt: Bluetooth's radio, on and off, and searching. The module's calls only say what is
 * wanted; the thread bt makes it so with NimBLE (bt-nimble.c), whose calls may wait seconds for the
 * C6, and sends the events. */
#include "bt.h"

#include <inttypes.h>

#include "c6.h"
#include "log.h"
#include "platform.h"

#define STACK 8192
#define READY_LIMIT_US (10 * 1000 * 1000) /* from NimBLE's start to BT_READY */
#define LONGEST_SLEEP_MS (60 * 60 * 1000)
#define NOT_DUE UINT64_MAX

typedef enum { BT_WAITING, BT_OFF, BT_STARTING, BT_ON, BT_STOPPING, BT_STUCK } Radio;
static const char *const radio_names[] = { "waiting for the C6", "off", "starting", "on",
                                           "stopping", "stuck", NULL };

/* Covers all below. Held during the events, and never during a call of bt-nimble.c other than
 * bt_nimble_event. */
static Lock bt_lock;
static Device *device;  /* NULL until the C6 is ready */
static Thread *thread;  /* NULL when it isn't running */
static Thread *stopper; /* waits for the thread to end, or NULL */

static Radio radio;     /* what it is */
static bool wanted;     /* what the module wants it to be */
static bool broken;     /* a restart was asked for: the thread only waits for it */
static uint64_t start_us; /* BT_STARTING: when that began */

static struct {
    bool running; /* the module waits for its end */
    bool begun;   /* its time counts */
    unsigned seconds;
    uint64_t end_us; /* once it has begun */
} search;
static bool searching; /* what NimBLE does */

static unsigned heard, lost; /* advertisements */

/* ---- What the thread does. With the lock held; true: something changed, so look again ---- */

static void ask_restart(void)
{
    broken = true;
    driver_ask_restart(&bt_driver.common);
}

static bool announce(void)
{
    if (radio != BT_WAITING || !c6_ready())
        return false;
    unlock(&bt_lock);
    Device *added = device_add(&bt_driver.common, "ESP32-C6 Bluetooth", NULL);
    lock(&bt_lock);
    device = added;
    if (added)
        radio = BT_OFF;
    else
        ask_restart();
    return true;
}

static void turn_on(void)
{
    radio = BT_STARTING;
    start_us = time_now_us();
    unlock(&bt_lock);
    bool started = bt_nimble_start();
    lock(&bt_lock);
    if (!started) {
        radio = BT_OFF;
        ask_restart();
    }
}

static void turn_off(void)
{
    radio = BT_STOPPING;
    unlock(&bt_lock);
    bool stopped = bt_nimble_stop();
    lock(&bt_lock);
    searching = false;
    radio = stopped ? BT_OFF : BT_STUCK;
    if (stopped)
        log_info("bt", "radio off");
    else
        ask_restart(); /* start() then refuses, and the driver is seen to have failed */
}

static bool switch_radio(void)
{
    if (wanted && radio == BT_OFF) {
        turn_on();
        return true;
    }
    if (!wanted && (radio == BT_STARTING || radio == BT_ON)) {
        turn_off();
        return true;
    }
    if (radio == BT_STARTING && time_now_us() - start_us > READY_LIMIT_US) {
        log_error("bt", "NimBLE and the C6 didn't get in step");
        ask_restart();
        return true;
    }
    return false;
}

/* The end first, so that many advertisements never put it off. */
static bool follow_search(void)
{
    bool on = search.running && radio == BT_ON;

    if (on && search.begun && time_now_us() >= search.end_us) {
        search.running = false;
        bluetooth_search_ended_event(device);
        return true;
    }
    if (on != searching && radio == BT_ON) {
        unlock(&bt_lock);
        bool done = bt_nimble_search(on);
        lock(&bt_lock);
        searching = on;
        if (!done)
            ask_restart();
        return true;
    }
    if (on && !search.begun) {
        bt_found_clear();
        search.begun = true;
        search.end_us = time_now_us() + (uint64_t)search.seconds * 1000000;
        return true;
    }
    return false;
}

static bool take_event(void)
{
    BtEvent event;
    BluetoothPeer peer;

    if (!bt_nimble_event(&event, &lost))
        return false;
    if (event.what == BT_HEARD) {
        heard++;
        if (search.running && search.begun && bt_found_add(&event.piece, time_now_us(), &peer))
            bluetooth_nearby_event(device, &peer);
    } else if (event.status != 0) {
        log_error("bt", "our own address: 0x%x", (unsigned)event.status);
        ask_restart();
    } else if (radio == BT_STARTING) {
        radio = BT_ON;
        log_info("bt", "radio on (%" PRIu64 " ms)", (time_now_us() - start_us) / 1000);
    }
    return true;
}

static uint32_t time_to_sleep_ms(void)
{
    uint64_t now_us = time_now_us();
    uint64_t due_us = NOT_DUE;

    if (broken)
        return FOREVER;
    if (radio == BT_STARTING)
        due_us = start_us + READY_LIMIT_US;
    else if (search.running && search.begun)
        due_us = search.end_us;
    if (due_us == NOT_DUE)
        return FOREVER;
    if (due_us <= now_us)
        return 0;
    uint64_t ms = (due_us - now_us) / 1000 + 1;
    return ms < LONGEST_SLEEP_MS ? (uint32_t)ms : LONGEST_SLEEP_MS;
}

static void run_bt(void *unused)
{
    (void)unused;
    lock(&bt_lock);
    while (!stopper) {
        if (!broken && (announce() || switch_radio() || follow_search() || take_event()))
            continue;
        uint32_t ms = time_to_sleep_ms();
        unlock(&bt_lock);
        thread_sleep(ms);
        lock(&bt_lock);
    }
    if (radio == BT_STARTING || radio == BT_ON)
        turn_off();
    thread = NULL;
    thread_wake(stopper);
    unlock(&bt_lock);
}

/* ---- The calls ---- */

/* With the lock held. */
static void wake(void)
{
    if (thread)
        thread_wake(thread);
}

void bt_c6_ready(void)
{
    lock(&bt_lock);
    wake();
    unlock(&bt_lock);
}

static Error set_on(Device *d, bool on)
{
    (void)d;
    lock(&bt_lock);
    wanted = on;
    if (!on)
        search.running = false;
    wake();
    unlock(&bt_lock);
    return OK;
}

/* Pairing doesn't exist yet, so nobody has a list. */
static Error set_paired(Device *d, const BluetoothPairing *list, unsigned count)
{
    (void)d;
    if (count == 0)
        return OK;
    return list ? ERROR_NOT_SUPPORTED : ERROR_BAD_REQUEST;
}

static Error start_search(Device *d, unsigned seconds)
{
    (void)d;
    lock(&bt_lock);
    bool good = wanted && !search.running && seconds > 0;
    if (good) {
        search.running = true;
        search.begun = false;
        search.seconds = seconds;
        wake();
    }
    unlock(&bt_lock);
    return good ? OK : ERROR_BAD_REQUEST;
}

static Error stop_search(Device *d)
{
    (void)d;
    lock(&bt_lock);
    bool good = wanted;
    search.running = false;
    wake();
    unlock(&bt_lock);
    return good ? OK : ERROR_BAD_REQUEST;
}

/* ---- Start and stop ---- */

/* The common part removes the device afterwards. */
static void stop(void)
{
    lock(&bt_lock);
    wanted = false;
    search.running = false;
    stopper = thread_self();
    wake();
    while (thread) {
        unlock(&bt_lock);
        thread_sleep(FOREVER);
        lock(&bt_lock);
    }
    stopper = NULL;
    device = NULL;
    if (radio != BT_STUCK)
        radio = BT_WAITING;
    unlock(&bt_lock);
}

/* Doesn't wait for the C6: the device comes when it is ready. */
static Error start(void)
{
    lock(&bt_lock);
    bool stuck = radio == BT_STUCK;
    if (!stuck) {
        broken = false;
        thread = thread_create("bt", run_bt, NULL, STACK, PRIORITY_HIGH);
    }
    bool created = thread != NULL;
    unlock(&bt_lock);
    if (stuck) {
        log_error("bt", "it didn't stop before: only a restart of the computer helps");
        return ERROR_NO_ANSWER;
    }
    return created ? OK : ERROR_NO_MEMORY;
}

void bt_init(void)
{
    lock_init(&bt_lock);
    bt_nimble_init();
}

static const Value values[] = {
    { "radio", VALUE_NAMED, &radio, .names = radio_names },
    { "searching", VALUE_BOOL, &searching, .help = "the C6 is listening for peers" },
    { "heard", VALUE_UNSIGNED, &heard, .help = "advertisements" },
    { "lost", VALUE_UNSIGNED, &lost, .help = "advertisements that came too fast" },
    { 0 },
};

/* It can't pair yet: pair and stop_pairing are NULL. */
BluetoothDriver bt_driver = {
    .common = { .part = { .name = "bt", .lock = &bt_lock, .values = values },
                .type = "bluetooth",
                .uses = &c6_driver,
                .start = start,
                .stop = stop },
    .set_on = set_on,
    .set_paired = set_paired,
    .search = start_search,
    .stop_search = stop_search,
};
