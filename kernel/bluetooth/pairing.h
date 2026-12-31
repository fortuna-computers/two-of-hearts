/* The pairing that is running: at most one.
 * Full description: doc/internals/bluetooth.md */
#ifndef BLUETOOTH_PAIRING_H
#define BLUETOOTH_PAIRING_H

#include "bluetooth/paired.h"
#include "devices/bluetooth.h"

/* With bluetooth_lock. */
extern bool pairing_running;

/* ---- For the thread, without bluetooth_lock, between device_begin and device_end ---- */

/* Ends in the driver a pairing that was given up. Before it gets the list, which then disconnects that peer. */
Error pairing_stop(Device *d);

/* Begins in the driver the one that was asked for. Only with the radio on, and after the search was stopped. */
Error pairing_follow(Device *d);

/* ---- With bluetooth_lock ---- */

/* Pairs with one of `nearby`, and returns at once: its entry in `paired` tells the rest. ERROR_BAD_REQUEST: the
 * radio is off, or this one is connected. ERROR_NOT_FOUND: not nearby. ERROR_IN_USE: another one is running.
 * ERROR_NO_MEMORY: also if too many are paired.
 * for_start: for the start without a keyboard, whose pairing any other one ends. */
Error pairing_start(const char *key, bool for_start);

/* The one for the start without a keyboard, or NULL. connected: the driver said so already. */
const Paired *pairing_of_start(bool *connected);

/* Gives that one up, if it is running. */
void pairing_withdraw(void);

/* Is one running, or does the driver still have to end one? Nothing can be searched then. */
bool pairing_is_busy(void);

/* Its entry is being removed. */
void pairing_give_up(void);

/* From the driver's events. */
void pairing_number(uint32_t number);
void pairing_ended(Error e, const BluetoothPairing *pairing);
void pairing_connected(const BluetoothAddress *address, bool connected);

/* The radio went off, or the driver away. why: a text that stays. */
void pairing_radio_off(const char *why);

/* Gives up one that takes too long. */
void pairing_check_time(uint64_t now_us);

/* When that is next needed, or UINT64_MAX. */
uint64_t pairing_due_us(void);

#endif
