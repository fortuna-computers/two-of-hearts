#include "bluetooth/pairing.h"

#include "bluetooth/first-keyboard.h"
#include "bluetooth/internal.h"
#include "bluetooth/nearby.h"
#include "bluetooth/peer.h"
#include "log.h"

#define LIMIT_US (65 * 1000000) /* the driver promises 60 s */
#define NOT_DUE UINT64_MAX

/* All with bluetooth_lock. */
bool pairing_running; /* `entry` isn't NULL */
static Paired *entry; /* what is being paired */
static bool is_for_start;
static bool its_connected; /* the driver said so, though the pairing hasn't ended */
static bool asked;    /* and the driver doesn't know yet */
static bool driver_pairs; /* this one, or if asked or without an entry, one that was given up */
static BluetoothAddress address; /* that it was found with */
static bool number_required;
static uint64_t limit_us = NOT_DUE;
static bool one_left; /* since the pairing began, this one disconnected and didn't come back: */
static BluetoothAddress who_left;

Error pairing_start(const char *key, bool for_start)
{
    BluetoothPeer peer = { 0 };
    bool found = nearby_peers_find(key, &peer);

    if (!bluetooth_radio_is_on() || paired_is_connected(key, &peer.address))
        return ERROR_BAD_REQUEST;
    if (!found)
        return ERROR_NOT_FOUND;
    if (!for_start)
        pairing_withdraw();
    if (entry)
        return ERROR_IN_USE;
    Error e = paired_begin(&peer, for_start, &entry);
    if (e != OK)
        return e;
    pairing_running = asked = true;
    is_for_start = for_start;
    its_connected = false;
    address = peer.address;
    number_required = !nearby_peers_is_close(&peer) && !bluetooth_pairs_without_number();
    limit_us = NOT_DUE;
    one_left = false;
    nearby_peers_pause(time_now_us());
    bluetooth_wake();
    return OK;
}

/* Its entry was told how it ended. The driver may still be pairing. */
static void end(Error e)
{
    bool tell = is_for_start || e == OK; /* any new one may be the keyboard that is missing */

    entry = NULL;
    is_for_start = false;
    pairing_running = asked = false;
    limit_us = NOT_DUE;
    nearby_peers_resume(time_now_us());
    if (tell)
        first_keyboard_tried(&address, e);
    bluetooth_wake();
}

static void fail(Error e, const char *why, bool undone)
{
    paired_failed(entry, why, undone);
    end(e);
}

void pairing_give_up(void)
{
    end(ERROR_BLUETOOTH_NOT_PAIRED);
}

const Paired *pairing_of_start(bool *connected)
{
    *connected = its_connected;
    return is_for_start ? entry : NULL;
}

void pairing_withdraw(void)
{
    if (!is_for_start)
        return;
    is_for_start = false; /* it didn't fail */
    paired_withdraw(entry);
    end(ERROR_IN_USE);
}

static const char *failure_text(Error e)
{
    switch (e) {
    case ERROR_BLUETOOTH_NO_NUMBER: return "too far: hold it closer and try again";
    case ERROR_BLUETOOTH_NOT_PAIRED: return "a wrong number, or it went away";
    default: return error_text(e);
    }
}

bool pairing_is_busy(void)
{
    return entry || driver_pairs;
}

/* ---- For the thread ---- */

Error pairing_stop(Device *d)
{
    lock(&bluetooth_lock);
    bool stop = driver_pairs && (!entry || asked);
    if (stop)
        driver_pairs = false;
    unlock(&bluetooth_lock);
    return stop ? bluetooth_stop_pairing(d) : OK;
}

Error pairing_follow(Device *d)
{
    lock(&bluetooth_lock);
    /* One that was asked for just now, after the search or an older pairing was looked at, waits for the next time. */
    bool start = asked && !driver_pairs && !nearby_peers_searching;
    BluetoothAddress its = address;
    bool required = number_required;
    if (start) { /* before the call, since the events may come at once */
        asked = false;
        driver_pairs = true;
        limit_us = time_now_us() + LIMIT_US;
    }
    unlock(&bluetooth_lock);
    if (!start)
        return OK;
    Error e = bluetooth_pair(d, &its, required);
    if (e == OK)
        return OK;
    lock(&bluetooth_lock);
    driver_pairs = false;
    if (entry && !asked) /* or else it was removed meanwhile */
        fail(e, failure_text(e == ERROR_BAD_REQUEST ? ERROR_BLUETOOTH_NOT_PAIRED : e), false);
    unlock(&bluetooth_lock);
    return e;
}

/* ---- The events ---- */

/* Or is this event of one that was given up? */
static bool is_of_entry(void)
{
    return entry && !asked && driver_pairs;
}

void pairing_number(uint32_t number)
{
    if (!is_of_entry())
        return;
    paired_show_number(entry, number);
    if (is_for_start)
        bluetooth_wake(); /* it shows the number too */
}

void pairing_ended(Error e, const BluetoothPairing *pairing)
{
    bool is_its = is_of_entry();

    driver_pairs = false;
    if (!is_its)
        return;
    if (e != OK) {
        fail(e, failure_text(e), true);
        return;
    }
    paired_succeeded(entry, pairing, !(one_left && peer_same_address(&who_left, &pairing->peer.address)));
    end(OK);
}

/* The new one may already have left when the pairing is told to have ended. */
void pairing_connected(const BluetoothAddress *whose, bool connected)
{
    if (entry && paired_may_be(entry, whose))
        its_connected = connected;
    if (!connected) {
        one_left = true;
        who_left = *whose;
    } else if (one_left && peer_same_address(&who_left, whose)) {
        one_left = false;
    }
}

void pairing_radio_off(const char *why)
{
    driver_pairs = false;
    if (entry)
        fail(ERROR_GONE, why, false);
}

/* ---- The time ---- */

void pairing_check_time(uint64_t now_us)
{
    if (!entry || now_us < limit_us)
        return;
    log_error("bluetooth", "the driver doesn't say how a pairing ended: given up");
    fail(ERROR_NO_ANSWER, "it took too long", false);
}

uint64_t pairing_due_us(void)
{
    return limit_us;
}
