/* What is paired: the list, how it is kept in the NVRAM, and the database /dev/bluetooth/paired.
 * Full description: doc/internals/bluetooth.md */
#ifndef BLUETOOTH_PAIRED_H
#define BLUETOOTH_PAIRED_H

#include "devices/bluetooth.h"
#include "resolver.h"
#include "value.h"

#define PAIRED_MAX 8

/* For the part: the first of the list, and the rows of each. With bluetooth_lock. */
typedef struct Paired Paired;
extern Paired *paired_first;
extern const Value paired_values[];

extern Resource paired_resource;

/* ---- For the thread, without bluetooth_lock ---- */

/* Reads the list from the NVRAM. Once, before all the others. */
void paired_load(void);

/* Writes it there, if it changed. */
void paired_save(void);

/* Gives it to the driver, if it doesn't have it. Between device_begin and device_end. */
Error paired_give(Device *d);

/* ---- For the events of the driver, with bluetooth_lock ---- */

/* The driver has no list. */
void paired_driver_started(void);

/* Nothing is connected any more. */
void paired_all_away(void);

/* The permanent address. One that isn't in the list is ignored. */
void paired_connected(const BluetoothAddress *address, bool connected);

/* ---- For pairing.c, with bluetooth_lock ---- */

/* Is the one with this key connected, or the one with this permanent address? */
bool paired_is_connected(const char *key, const BluetoothAddress *address);

/* Its entry, new or not, begins to be paired. It ends with one of the three below, unless it is removed before, which
 * calls pairing_give_up. ERROR_NO_MEMORY: also if there is no room for one more. for_start: the oldest that isn't
 * connected makes room, once this one is paired. */
Error paired_begin(const BluetoothPeer *peer, bool for_start, Paired **begun);
void paired_show_number(Paired *p, uint32_t number);
void paired_succeeded(Paired *p, const BluetoothPairing *pairing, bool connected);

/* error: a text that stays. undone: the driver ended it, and so this one isn't connected. An earlier pairing of it is
 * kept. */
void paired_failed(Paired *p, const char *error, bool undone);

/* As if it had never begun: only an earlier pairing of it stays. */
void paired_withdraw(Paired *p);

/* While it is being paired: is this permanent address its own? One that no other entry has must be. */
bool paired_may_be(const Paired *p, const BluetoothAddress *address);

/* ---- For the start without a keyboard, with bluetooth_lock ---- */

/* How many keyboards are paired, and the name of the last, which may be "". */
unsigned paired_keyboards(const char **name);

const char *paired_name(const Paired *p);
const char *paired_number(const Paired *p); /* to be typed on it now, or "" */

#endif
