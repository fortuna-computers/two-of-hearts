/* One pairing, from the connection to its end. All with bt_lock, and the thread bt releases it to call
 * NimBLE. The module's calls only say what is
 * wanted; the thread follows. */
#include "bt.h"

#include <inttypes.h>

#include "log.h"
#include "platform.h"

/* NimBLE's own limits, 10 s to connect and 30 for each step, could add up to more than the 60 that the
 * driver promises. */
#define LIMIT_US (50 * 1000 * 1000)
#define CONNECT_LIMIT_MS 10000
#define END_LIMIT_US (6 * 1000 * 1000) /* a peer that is silent is given up sooner */
#define NUMBERS 1000000 /* a number to type is below it */
#define NOT_DUE UINT64_MAX

typedef struct {
    BluetoothPeer peer;
    bool number_required;
    uint64_t limit_us;
} Pairing;

/* Changed by the module's calls. */
static Pairing wanted;
static bool running; /* the module waits for its end */
static bool begun;   /* the thread has taken it */

/* Only the thread's: what NimBLE does. */
static Pairing current;
static enum { IDLE, CONNECTING, ENCRYPTING, ENDING } stage;
static bool attempt; /* to connect: its event will come */
static BtLink link = BT_NO_LINK;
static BluetoothAddress address; /* the permanent one, once connected */
static Error result;             /* ENDING: for the module, if it still waits */
static uint64_t end_limit_us;    /* ENDING */

/* ---- For the calls ---- */

bool bt_pairing_start(const BluetoothPeer *peer, bool number_required)
{
    if (running)
        return false;
    running = true;
    begun = false;
    wanted = (Pairing){ *peer, number_required, time_now_us() + LIMIT_US };
    return true;
}

void bt_pairing_stop(void)
{
    running = false;
}

/* ---- The end: what was made is undone before the module hears of it ---- */

/* Does the module wait for what the thread does? */
static bool is_current(void)
{
    return running && begun;
}

/* bt_pairing_follow finishes it, once nothing is connected. */
static void end(Error e)
{
    BtLink its = link;
    bool good = true;

    stage = ENDING;
    result = e;
    end_limit_us = time_now_us() + END_LIMIT_US;
    unlock(&bt_lock);
    if (attempt)
        good = bt_link_stop_waiting();
    else if (its != BT_NO_LINK)
        good = bt_link_disconnect(its);
    lock(&bt_lock);
    if (!good)
        bt_ask_restart();
}

static void fail(const char *why, int status)
{
    log_info("bt", "\"%s\" not paired: %s (0x%x)", current.peer.name, why, (unsigned)status);
    end(ERROR_BLUETOOTH_NOT_PAIRED);
}

static void finish(Device *d)
{
    BluetoothAddress undone = address;

    unlock(&bt_lock);
    bt_link_keys_forget(&undone);
    lock(&bt_lock);
    bt_paired_check_keys(); /* the list may have older ones for it, and those that made room */
    stage = IDLE;
    if (is_current()) {
        running = false;
        bluetooth_paired_event(d, result, NULL);
    }
}

/* ---- The steps ---- */

/* NimBLE has room for the keys of 8. Those of one that is away come back when this ends. */
static void make_room(void)
{
    BluetoothAddress present[BT_PAIRED_MAX];

    unlock(&bt_lock);
    unsigned count = bt_link_keys_list(present), i = 0;
    lock(&bt_lock);
    if (count < BT_PAIRED_MAX)
        return;
    while (i < count - 1 && bt_paired_is_connected(&present[i]))
        i++;
    unlock(&bt_lock);
    bt_link_keys_forget(&present[i]);
    lock(&bt_lock);
}

static void begin(void)
{
    begun = true;
    current = wanted;
    address = current.peer.address;
    stage = CONNECTING;
    unlock(&bt_lock);
    bt_link_keys_forget(&address); /* with older ones NimBLE wouldn't pair */
    lock(&bt_lock);
    make_room();
    unlock(&bt_lock);
    attempt = bt_link_connect(&current.peer.address, CONNECT_LIMIT_MS);
    lock(&bt_lock);
    if (!attempt)
        end(ERROR_BLUETOOTH_NOT_PAIRED);
}

static void connected(BtLink its)
{
    bool unused;

    stage = ENCRYPTING;
    link = its;
    unlock(&bt_lock);
    bool good = bt_link_look(its, &address, &unused);
    if (good) {
        bt_link_keys_forget(&address); /* again: only now is the permanent address known */
        good = bt_link_encrypt(its);
    }
    lock(&bt_lock);
    if (!good)
        end(ERROR_BLUETOOTH_NOT_PAIRED);
}

static void show_number(Device *d)
{
    uint32_t number;

    random_bytes(&number, sizeof number);
    number %= NUMBERS;
    unlock(&bt_lock);
    bool good = bt_link_give_number(link, number);
    lock(&bt_lock);
    if (!good)
        end(ERROR_BLUETOOTH_NOT_PAIRED);
    else if (is_current())
        bluetooth_type_number_event(d, number);
}

static void encrypted(Device *d)
{
    BluetoothPairing pairing = { .peer = current.peer };
    bool confirmed = false;

    unlock(&bt_lock);
    bool good = bt_link_look(link, &address, &confirmed);
    pairing.peer.address = address;
    good = good && bt_link_keys_get(&pairing);
    lock(&bt_lock);
    if (!is_current())
        return; /* bt_pairing_follow ends it */
    if (good && current.number_required && !confirmed) {
        log_info("bt", "\"%s\" paired only without the number: undone", pairing.peer.name);
        end(ERROR_BLUETOOTH_NO_NUMBER);
        return;
    }
    if (!good || !bt_paired_add(d, &pairing, link)) {
        end(ERROR_BLUETOOTH_NOT_PAIRED);
        return;
    }
    log_info("bt", "\"%s\" paired, %s", pairing.peer.name, confirmed ? "with the number" : "without a number");
    stage = IDLE;
    link = BT_NO_LINK;
    running = false;
    bt_paired_check_keys(); /* another one may have made room */
    bluetooth_paired_event(d, OK, &pairing);
}

/* ---- For the thread ---- */

bool bt_pairing_is_busy(void)
{
    return running || stage != IDLE;
}

bool bt_pairing_follow(Device *d)
{
    if (stage == IDLE) {
        if (running)
            begin();
        return running;
    }
    if (stage != ENDING) {
        if (!is_current())
            end(ERROR_BLUETOOTH_NOT_PAIRED); /* nobody hears it */
        else if (time_now_us() >= current.limit_us)
            fail("it took too long", 0);
        else
            return false;
        return true;
    }
    if (!attempt && link == BT_NO_LINK) {
        finish(d);
        return true;
    }
    if (time_now_us() < end_limit_us)
        return false;
    log_error("bt", "\"%s\" doesn't disconnect", current.peer.name);
    bt_ask_restart();
    return true;
}

static void connect_ended(const BtEvent *event)
{
    attempt = false;
    if (stage == CONNECTING && event->status == 0) {
        connected(event->link);
    } else if (stage == CONNECTING) {
        fail(bt_link_words(event->status), event->status);
    } else if (event->status == 0) { /* it connected just as we gave up */
        link = event->link;
        end(result);
    }
}

void bt_pairing_event(Device *d, const BtEvent *event)
{
    if (event->what == BT_CONNECTED) {
        connect_ended(event);
    } else if (event->what == BT_DISCONNECTED) { /* there is only one; maybe it never was told as connected */
        attempt = false;
        link = BT_NO_LINK;
        if (stage != ENDING)
            fail(bt_link_words(event->status), event->status);
    } else if (stage != ENCRYPTING) {
        return;
    } else if (event->status != 0) {
        fail(bt_link_words(event->status), event->status);
    } else if (event->what == BT_ASKS_NUMBER) {
        show_number(d);
    } else if (event->what == BT_ENCRYPTED) {
        encrypted(d);
    }
}

uint64_t bt_pairing_due_us(void)
{
    return stage == IDLE ? NOT_DUE : stage == ENDING ? end_limit_us : current.limit_us;
}

void bt_pairing_radio_off(void)
{
    running = attempt = false;
    stage = IDLE;
    link = BT_NO_LINK;
}
