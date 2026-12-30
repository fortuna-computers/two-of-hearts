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

#endif
