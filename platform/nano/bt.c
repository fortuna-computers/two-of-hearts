/* The driver bt: Bluetooth's radio, on and off, searching, and what the radio does when. The module's
 * calls only say what is wanted; the thread bt makes it so with NimBLE (bt-nimble.c, bt-link.c), whose
 * calls may wait seconds for the C6, and sends the events. Pairing is in bt-pairing.c, and the paired
 * peers in bt-paired.c. */
#include "bt.h"

#include <inttypes.h>
#include <string.h>

#include "c6.h"
#include "log.h"
#include "platform.h"

#define STACK 8192
#define READY_LIMIT_US (10 * 1000 * 1000) /* from NimBLE's start to BT_READY */
#define CALL_LIMIT_MS 5000 /* a paired peer that a search heard */
#define END_LIMIT_US (5 * 1000 * 1000)
#define LONGEST_SLEEP_MS (60 * 60 * 1000)
#define NOT_DUE UINT64_MAX

typedef enum { BT_WAITING, BT_OFF, BT_STARTING, BT_ON, BT_STOPPING, BT_STUCK } Radio;
static const char *const radio_names[] = { "waiting for the C6", "off", "starting", "on",
                                           "stopping", "stuck", NULL };

Lock bt_lock; /* covers all below */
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

/* What the radio does: NimBLE can't search and connect at once. In the order of their importance. */
typedef enum { NOTHING, PAIRING, CALLING, SEARCHING, WAITING } Activity;
static const char *const activity_names[] = { "nothing", "pairing", "calling a paired peer", "searching",
                                              "waiting for paired peers", NULL };
static Activity activity;
static bool ending; /* CALLING or WAITING, until the event that ends it */
static uint64_t end_limit_us;
static BluetoothAddress awaited[BT_PAIRED_MAX]; /* WAITING: for these */
static unsigned awaited_count;
static bool call; /* a search heard this one: */
static BluetoothAddress called;

static unsigned heard, lost; /* advertisements */

/* ---- What the thread does. With the lock held; true: something changed, so look again ---- */

void bt_ask_restart(void)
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
        bt_ask_restart();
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
        bt_ask_restart();
    }
}

static void turn_off(void)
{
    radio = BT_STOPPING;
    activity = NOTHING;
    ending = call = false;
    bt_pairing_radio_off();
    bt_paired_radio_off(stopper ? NULL : device);
    unlock(&bt_lock);
    bool stopped = bt_nimble_stop();
    lock(&bt_lock);
    radio = stopped ? BT_OFF : BT_STUCK;
    if (stopped)
        log_info("bt", "radio off");
    else
        bt_ask_restart(); /* start() then refuses, and the driver is seen to have failed */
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
        bt_ask_restart();
        return true;
    }
    return false;
}

/* It ends in time also while something else keeps the radio busy. */
static bool end_search(void)
{
    if (!search.running || !search.begun || time_now_us() < search.end_us)
        return false;
    search.running = false;
    bluetooth_search_ended_event(device);
    return true;
}

static bool begin_search(void)
{
    if (activity != SEARCHING || !search.running || search.begun)
        return false;
    bt_found_begin();
    search.begun = true;
    search.end_us = time_now_us() + (uint64_t)search.seconds * 1000000;
    return true;
}

/* ---- What the radio does ---- */

static bool is_among(const BluetoothAddress *address, const BluetoothAddress *all, unsigned count)
{
    for (unsigned i = 0; i < count; i++)
        if (bt_same_address(&all[i], address))
            return true;
    return false;
}

static Activity choose(BluetoothAddress next[BT_PAIRED_MAX], unsigned *count)
{
    *count = 0;
    /* Before all else NimBLE must have the right keys, for which the radio must do nothing. */
    if (bt_paired_keys_differ())
        return NOTHING;
    if (bt_pairing_is_busy())
        return PAIRING;
    *count = bt_paired_awaited(next);
    if (search.running)
        return call && is_among(&called, next, *count) ? CALLING : SEARCHING;
    return *count > 0 ? WAITING : NOTHING;
}

static bool begin_activity(Activity next)
{
    bool good = true;

    call = false;
    activity = next;
    if (next == NOTHING || next == PAIRING) /* bt_pairing_follow does the rest */
        return next == PAIRING;
    BluetoothAddress one = called, all[BT_PAIRED_MAX];
    unsigned count = awaited_count;
    memcpy(all, awaited, sizeof all);
    unlock(&bt_lock);
    if (next == SEARCHING)
        good = bt_nimble_search(true);
    else if (next == CALLING)
        good = bt_link_connect(&one, CALL_LIMIT_MS);
    else
        good = bt_link_wait(all, count);
    lock(&bt_lock);
    if (!good)
        bt_ask_restart();
    return true;
}

static void end_activity(void)
{
    bool is_search = activity == SEARCHING;

    ending = !is_search;
    end_limit_us = time_now_us() + END_LIMIT_US;
    unlock(&bt_lock);
    bool good = is_search ? bt_nimble_search(false) : bt_link_stop_waiting();
    lock(&bt_lock);
    if (is_search)
        activity = NOTHING;
    if (!good)
        bt_ask_restart();
}

/* The one place that decides it. */
static bool follow_radio(void)
{
    BluetoothAddress next_awaited[BT_PAIRED_MAX];
    unsigned count;

    if (radio != BT_ON)
        return false;
    if (activity == PAIRING) {
        if (bt_pairing_is_busy())
            return bt_pairing_follow(device);
        activity = NOTHING;
    }
    if (ending) {
        if (time_now_us() < end_limit_us)
            return false;
        log_error("bt", "NimBLE doesn't say how a connection ended");
        bt_ask_restart();
        return true;
    }
    Activity next = choose(next_awaited, &count);
    bool same = next == activity &&
                (next != WAITING ||
                 (count == awaited_count && memcmp(next_awaited, awaited, count * sizeof *awaited) == 0));
    /* A call ends by itself, soon, unless a pairing or new keys can't wait for it. */
    if (activity == CALLING && (next == SEARCHING || next == WAITING))
        return false;
    if (activity != NOTHING) {
        if (!same)
            end_activity();
        return !same;
    }
    if (next == NOTHING && bt_paired_keys_differ()) {
        bt_paired_write_keys();
        return true;
    }
    memcpy(awaited, next_awaited, sizeof awaited);
    awaited_count = count;
    return begin_activity(next);
}

/* ---- What NimBLE says ---- */

static void take_heard(const BtPiece *piece)
{
    BluetoothAddress away[BT_PAIRED_MAX];
    BluetoothPeer peer;

    heard++;
    if (!search.running || !search.begun)
        return;
    if (is_among(&piece->address, away, bt_paired_awaited(away))) {
        call = true;
        called = piece->address;
    }
    if (bt_found_add(piece, time_now_us(), &peer))
        bluetooth_nearby_event(device, &peer);
}

/* A connection of nobody yet: the radio was calling or waiting. */
static void take_connection(const BtEvent *event)
{
    bool ended_by_us = ending;

    if (activity != CALLING && activity != WAITING)
        return;
    activity = NOTHING;
    ending = false;
    if (event->what == BT_CONNECTED && event->status == 0)
        bt_paired_link(event->link);
    else if (!ended_by_us)
        bt_paired_link_failed(event->status);
}

static void take_ready(int status)
{
    if (status != 0) {
        log_error("bt", "our own address: 0x%x", (unsigned)status);
        bt_ask_restart();
    } else if (radio == BT_STARTING) {
        radio = BT_ON;
        log_info("bt", "radio on (%" PRIu64 " ms)", (time_now_us() - start_us) / 1000);
    }
}

static bool take_event(void)
{
    BtEvent event;

    if (!bt_nimble_event(&event, &lost))
        return false;
    if (event.what == BT_HEARD) {
        take_heard(&event.piece);
    } else if (event.what == BT_READY) {
        take_ready(event.status);
    } else if (event.what == BT_SEARCH_BROKEN) {
        if (activity == SEARCHING)
            activity = NOTHING; /* follow_radio begins it again */
    } else if (!bt_paired_event(device, &event)) {
        if (activity == PAIRING)
            bt_pairing_event(device, &event);
        else if (event.what == BT_CONNECTED || event.what == BT_DISCONNECTED)
            take_connection(&event);
    }
    return true;
}

static uint64_t sooner(uint64_t a, uint64_t b)
{
    return a < b ? a : b;
}

static uint32_t time_to_sleep_ms(void)
{
    uint64_t now_us = time_now_us();
    uint64_t due_us = NOT_DUE;

    if (broken)
        return FOREVER;
    if (radio == BT_STARTING)
        due_us = start_us + READY_LIMIT_US;
    if (radio == BT_ON) {
        due_us = sooner(bt_pairing_due_us(), bt_paired_due_us());
        if (search.running && search.begun)
            due_us = sooner(due_us, search.end_us);
        if (ending)
            due_us = sooner(due_us, end_limit_us);
    }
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
        if (!broken && (announce() || switch_radio() || end_search() || begin_search() ||
                        (radio == BT_ON && bt_paired_follow_links()) || follow_radio() || take_event()))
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

void bt_wake(void)
{
    if (thread)
        thread_wake(thread);
}

void bt_c6_ready(void)
{
    lock(&bt_lock);
    bt_wake();
    unlock(&bt_lock);
}

static Error set_on(Device *d, bool on)
{
    (void)d;
    lock(&bt_lock);
    wanted = on;
    if (!on) { /* no event comes after this */
        search.running = false;
        bt_pairing_stop();
        bt_found_clear();
    }
    bt_wake();
    unlock(&bt_lock);
    return OK;
}

static Error set_paired(Device *d, const BluetoothPairing *list, unsigned count)
{
    (void)d;
    lock(&bt_lock);
    Error e = bt_paired_set(list, count);
    bt_wake();
    unlock(&bt_lock);
    return e;
}

static Error pair(Device *d, const BluetoothAddress *address, bool number_required)
{
    BluetoothPeer peer;
    Error e = ERROR_BAD_REQUEST;

    (void)d;
    lock(&bt_lock);
    if (wanted && address && bt_found_get(address, &peer) && !bt_paired_is_connected(address)) {
        if (bt_paired_links() == BT_CONNECTED_MAX)
            e = ERROR_NO_MEMORY;
        else if (bt_pairing_start(&peer, number_required))
            e = OK;
        bt_wake();
    }
    unlock(&bt_lock);
    return e;
}

static Error stop_pairing(Device *d)
{
    (void)d;
    lock(&bt_lock);
    bool good = wanted;
    bt_pairing_stop();
    bt_wake();
    unlock(&bt_lock);
    return good ? OK : ERROR_BAD_REQUEST;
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
        bt_wake();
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
    bt_wake();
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
    bt_pairing_stop();
    bt_found_clear();
    stopper = thread_self();
    bt_wake();
    while (thread) {
        unlock(&bt_lock);
        thread_sleep(FOREVER);
        lock(&bt_lock);
    }
    stopper = NULL;
    device = NULL;
    bt_paired_clear();
    if (radio != BT_STUCK)
        radio = BT_WAITING;
    unlock(&bt_lock);
    bt_hid_stop();
}

/* Doesn't wait for the C6: the device comes when it is ready. */
static Error start(void)
{
    lock(&bt_lock);
    bool stuck = radio == BT_STUCK;
    bool hid = !stuck && bt_hid_start();
    if (hid) {
        broken = false;
        thread = thread_create("bt", run_bt, NULL, STACK, PRIORITY_HIGH);
    }
    bool created = thread != NULL;
    unlock(&bt_lock);
    if (stuck) {
        log_error("bt", "it didn't stop before: only a restart of the computer helps");
        return ERROR_NO_ANSWER;
    }
    if (hid && !created)
        bt_hid_stop();
    return created ? OK : ERROR_NO_MEMORY;
}

void bt_init(void)
{
    lock_init(&bt_lock);
    bt_nimble_init();
    bt_hid_init();
}

static const Value values[] = {
    { "radio", VALUE_NAMED, &radio, .names = radio_names },
    { "doing", VALUE_NAMED, &activity, .names = activity_names, .help = "what the radio does" },
    { "peers", VALUE_LIST, &bt_paired_first, .next = offsetof(BtPaired, next), .item = bt_paired_values },
    { "heard", VALUE_UNSIGNED, &heard, .help = "advertisements" },
    { "lost", VALUE_UNSIGNED, &lost, .help = "advertisements that came too fast" },
    { 0 },
};

static Error disconnect_all(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part, (void)arguments, (void)answer, (void)size;
    lock(&bt_lock);
    bt_paired_disconnect_all();
    bt_wake();
    unlock(&bt_lock);
    return OK;
}

static const Action actions[] = {
    { "disconnect", .help = "disconnects all paired peers, which then come back", .run = disconnect_all },
    { 0 },
};

BluetoothDriver bt_driver = {
    .common = { .part = { .name = "bt", .lock = &bt_lock, .values = values, .actions = actions },
                .type = "bluetooth",
                .uses = &c6_driver,
                .start = start,
                .stop = stop },
    .set_on = set_on,
    .set_paired = set_paired,
    .search = start_search,
    .stop_search = stop_search,
    .pair = pair,
    .stop_pairing = stop_pairing,
};
