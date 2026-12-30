/* The emulator's Bluetooth: four invented peers. A paired keyboard or mouse that connects
 * appears as another device of its own driver (input.c). */
#include "devices/bluetooth.h"

#include <stdio.h>
#include <string.h>

#include "log.h"
#include "pc.h"
#include "platform.h"

#define STACK 8192
#define REPORT_US (100 * 1000)   /* between two reports of a search */
#define ROUND_US (1000 * 1000)   /* a search reports all the peers this often */
#define PAIR_US (500 * 1000)     /* to the number, or to the end without one */
#define TYPE_US (2000 * 1000)    /* the keyboard "types" the number */
#define CONNECT_US (500 * 1000)  /* a paired peer appears */
#define PAIRINGS 16
#define NUMBERS 1000000          /* a number to type is below it */
#define NOT_DUE UINT64_MAX

typedef struct {
    const char *name;
    BluetoothKind kind;
    int8_t signal;
    bool types_number;
    void (*connect)(bool connected); /* NULL: it never pairs */
} Invented;

static const Invented invented[] = {
    { "Test keyboard", BLUETOOTH_KEYBOARD, -50, true, input_connect_paired_keyboard },
    { "Test mouse", BLUETOOTH_MOUSE, -60, false, input_connect_paired_mouse },
    { "Test speaker", BLUETOOTH_OTHER, -70, false, NULL },
    { "Test simple keyboard", BLUETOOTH_KEYBOARD, -30, false, input_connect_simple_keyboard },
};
#define PEERS ((int)(sizeof invented / sizeof invented[0]))
#define REPORTS (2 * PEERS) /* each one without its name and then with it */

/* Covers all below, and is held during the events and the calls to input.c, which never calls
 * back. */
static Lock bt_lock;
static Device *device;  /* NULL before start() has added it, and from stop() on */
static Thread *thread;  /* NULL when it isn't running */
static Thread *stopper; /* waits for the thread to end, or NULL */

static bool radio_on, fail_next;

static struct {
    bool found; /* by a search, since the radio was turned on */
    bool connected;
    uint64_t connect_us; /* when it connects by itself, or NOT_DUE */
} peers[PEERS];

static BluetoothPairing paired[PAIRINGS];
static unsigned paired_count;

static struct {
    bool running;
    uint64_t end_us, round_us, report_us; /* this round's start, and the next report */
    int next;                             /* below REPORTS */
} search;

static struct {
    bool running, typing, fails, number_required;
    int peer;
    uint64_t due_us;
} pairing;

/* ---- The peers ---- */

static BluetoothPeer describe(int peer)
{
    BluetoothPeer p = { .address = { .bytes = { 2, 0, 0, 0, 0, (uint8_t)(peer + 1) } },
                        .kind = invented[peer].kind,
                        .signal = invented[peer].signal };

    strcpy(p.name, invented[peer].name);
    return p;
}

static int find_peer(const BluetoothAddress *address)
{
    for (int i = 0; i < PEERS; i++) {
        BluetoothPeer p = describe(i);

        if (!address->random && memcmp(address->bytes, p.address.bytes, sizeof address->bytes) == 0)
            return i;
    }
    return -1;
}

/* The same every run, so that a pairing kept from an earlier one still works. */
static void make_keys(int peer, BluetoothPairing *out)
{
    *out = (BluetoothPairing){ .peer = describe(peer) };
    out->keys_size = (uint16_t)snprintf((char *)out->keys, sizeof out->keys,
                                        "two-of-hearts test keys %d", peer + 1);
}

static bool has_right_keys(int peer, const BluetoothPairing *given)
{
    BluetoothPairing right;

    make_keys(peer, &right);
    return invented[peer].connect && given->keys_size == right.keys_size &&
           memcmp(given->keys, right.keys, right.keys_size) == 0;
}

/* With the lock held, as all that follow until the thread's. */
static void set_connected(int peer, bool connected)
{
    peers[peer].connect_us = NOT_DUE;
    if (peers[peer].connected == connected)
        return;
    peers[peer].connected = connected;
    log_info("bt", "%s %s", invented[peer].name, connected ? "connected" : "disconnected");
    invented[peer].connect(connected);
    if (device) { /* not while the driver stops */
        BluetoothPeer p = describe(peer);

        bluetooth_connected_event(device, &p.address, connected);
    }
}

/* Makes each peer what the list says: the ones no longer in it disconnect now, and the ones
 * with the right keys connect in a while. */
static void follow_list(void)
{
    bool listed[PEERS] = { false }, right[PEERS] = { false };

    for (unsigned i = 0; i < paired_count; i++) {
        int peer = find_peer(&paired[i].peer.address);

        if (peer < 0) {
            log_info("bt", "paired: nothing has the address of \"%.*s\"",
                     (int)sizeof paired[i].peer.name, paired[i].peer.name);
            continue;
        }
        listed[peer] = true;
        if (has_right_keys(peer, &paired[i]))
            right[peer] = true;
        else
            log_info("bt", "paired: wrong keys for %s", invented[peer].name);
    }
    for (int i = 0; i < PEERS; i++) {
        if (peers[i].connected && !listed[i])
            set_connected(i, false);
        if (!radio_on || !right[i] || peers[i].connected)
            peers[i].connect_us = NOT_DUE;
        else if (peers[i].connect_us == NOT_DUE)
            peers[i].connect_us = time_now_us() + CONNECT_US;
    }
}

static void turn_off(void)
{
    radio_on = false;
    search.running = false;
    pairing.running = false;
    for (int i = 0; i < PEERS; i++) {
        if (peers[i].connected)
            set_connected(i, false);
        peers[i].connect_us = NOT_DUE;
        peers[i].found = false;
    }
}

/* ---- What the thread does when it is due. With the lock held ---- */

static void report_next(void)
{
    int peer = search.next / 2;
    bool named = search.next % 2;
    BluetoothPeer p = describe(peer);

    if (++search.next < REPORTS) {
        search.report_us += REPORT_US;
    } else {
        search.next = 0;
        search.round_us += ROUND_US;
        search.report_us = search.round_us + REPORT_US;
    }
    if (peers[peer].connected)
        return;
    if (!named)
        p.name[0] = '\0';
    peers[peer].found = true;
    bluetooth_nearby_event(device, &p);
}

static void end_pairing(void)
{
    int peer = pairing.peer;
    BluetoothPairing result;

    pairing.running = false;
    if (!invented[peer].connect || pairing.fails) {
        bluetooth_paired_event(device, ERROR_BLUETOOTH_NOT_PAIRED, NULL);
        return;
    }
    if (pairing.number_required && !invented[peer].types_number) {
        bluetooth_paired_event(device, ERROR_BLUETOOTH_NO_NUMBER, NULL);
        return;
    }
    make_keys(peer, &result);
    set_connected(peer, true);
    bluetooth_paired_event(device, OK, &result);
}

static void continue_pairing(void)
{
    if (!invented[pairing.peer].types_number || pairing.typing) {
        end_pairing();
        return;
    }

    uint32_t number;

    random_bytes(&number, sizeof number);
    pairing.typing = true;
    pairing.due_us += TYPE_US;
    bluetooth_type_number_event(device, number % NUMBERS);
}

/* Does one thing that is due. False if nothing is. */
static bool do_due(uint64_t now_us)
{
    for (int i = 0; i < PEERS; i++)
        if (now_us >= peers[i].connect_us) {
            set_connected(i, true);
            return true;
        }
    if (pairing.running && now_us >= pairing.due_us) {
        continue_pairing();
        return true;
    }
    if (!search.running)
        return false;
    /* A report that was due before the end still comes when the thread is late. */
    if (now_us >= search.report_us && search.report_us < search.end_us) {
        report_next();
        return true;
    }
    if (now_us >= search.end_us) {
        search.running = false;
        bluetooth_search_ended_event(device);
        return true;
    }
    return false;
}

static uint64_t next_due_us(void)
{
    uint64_t due_us = pairing.running ? pairing.due_us : NOT_DUE;

    for (int i = 0; i < PEERS; i++)
        if (peers[i].connect_us < due_us)
            due_us = peers[i].connect_us;
    if (search.running) {
        uint64_t search_us = search.report_us < search.end_us ? search.report_us : search.end_us;
        if (search_us < due_us)
            due_us = search_us;
    }
    return due_us;
}

static void run_bt(void *arg)
{
    (void)arg;
    lock(&bt_lock);
    while (!stopper) {
        uint64_t now_us = time_now_us();

        if (do_due(now_us))
            continue;
        uint64_t due_us = next_due_us();
        unlock(&bt_lock);
        thread_sleep(due_us == NOT_DUE ? FOREVER : (uint32_t)((due_us - now_us + 999) / 1000));
        lock(&bt_lock);
    }
    thread = NULL;
    thread_wake(stopper);
    unlock(&bt_lock);
}

/* ---- The calls ---- */

/* With the lock held. Makes the thread see a new time. */
static void wake(void)
{
    if (thread) /* not yet, in the module's added_event() */
        thread_wake(thread);
}

static Error set_on(Device *d, bool on)
{
    (void)d;
    lock(&bt_lock);
    if (on && !radio_on) {
        radio_on = true;
        follow_list();
        wake();
    } else if (!on && radio_on) {
        turn_off();
    }
    unlock(&bt_lock);
    return OK;
}

static Error set_paired(Device *d, const BluetoothPairing *list, unsigned count)
{
    (void)d;
    if (count > PAIRINGS)
        return ERROR_NO_MEMORY;
    if (count > 0 && !list)
        return ERROR_BAD_REQUEST;
    lock(&bt_lock);
    if (count > 0)
        memcpy(paired, list, count * sizeof *list);
    paired_count = count;
    follow_list();
    wake();
    unlock(&bt_lock);
    return OK;
}

static Error start_search(Device *d, unsigned seconds)
{
    (void)d;
    lock(&bt_lock);
    bool good = radio_on && !search.running && seconds > 0;
    if (good) {
        uint64_t now_us = time_now_us();

        search.running = true;
        search.end_us = now_us + (uint64_t)seconds * 1000000;
        search.round_us = now_us;
        search.report_us = now_us + REPORT_US;
        search.next = 0;
        wake();
    }
    unlock(&bt_lock);
    return good ? OK : ERROR_BAD_REQUEST;
}

static Error stop_search(Device *d)
{
    (void)d;
    lock(&bt_lock);
    bool good = radio_on;
    if (good)
        search.running = false;
    unlock(&bt_lock);
    return good ? OK : ERROR_BAD_REQUEST;
}

static Error pair(Device *d, const BluetoothAddress *address, bool number_required)
{
    (void)d;
    lock(&bt_lock);
    int peer = address ? find_peer(address) : -1;
    bool good = radio_on && !pairing.running && peer >= 0 && peers[peer].found &&
                !peers[peer].connected;
    if (good) {
        pairing.running = true;
        pairing.typing = false;
        pairing.number_required = number_required;
        pairing.fails = fail_next;
        fail_next = false;
        pairing.peer = peer;
        pairing.due_us = time_now_us() + PAIR_US;
        wake();
    }
    unlock(&bt_lock);
    return good ? OK : ERROR_BAD_REQUEST;
}

static Error stop_pairing(Device *d)
{
    (void)d;
    lock(&bt_lock);
    bool good = radio_on;
    if (good)
        pairing.running = false;
    unlock(&bt_lock);
    return good ? OK : ERROR_BAD_REQUEST;
}

/* ---- For the emulator itself ---- */

void bt_init(void)
{
    lock_init(&bt_lock);
}

void bt_fail_next_pairing(void)
{
    lock(&bt_lock);
    fail_next = true;
    unlock(&bt_lock);
}

/* ---- Start and stop ---- */

static Error start(void);

static void stop(void)
{
    lock(&bt_lock);
    device = NULL;
    turn_off();
    stopper = thread_self();
    wake();
    while (thread) {
        unlock(&bt_lock);
        thread_sleep(FOREVER);
        lock(&bt_lock);
    }
    stopper = NULL;
    unlock(&bt_lock);
}

BluetoothDriver bt_driver = {
    .common = { .part = { .name = "bt" }, .type = "bluetooth", .start = start, .stop = stop },
    .set_on = set_on,
    .set_paired = set_paired,
    .search = start_search,
    .stop_search = stop_search,
    .pair = pair,
    .stop_pairing = stop_pairing,
};

static Error start(void)
{
    lock(&bt_lock);
    paired_count = 0;
    turn_off(); /* also sets each peer's time to NOT_DUE before the first thread */
    unlock(&bt_lock);

    Device *added = device_add(&bt_driver.common, "PC Bluetooth", NULL);
    if (!added)
        return ERROR_NO_MEMORY;

    lock(&bt_lock);
    device = added;
    thread = thread_create("bt", run_bt, NULL, STACK, PRIORITY_HIGH);
    bool created = thread != NULL;
    if (!created)
        device = NULL;
    unlock(&bt_lock);
    if (created)
        return OK;
    device_remove(added);
    return ERROR_NO_MEMORY;
}
