/* The start without a keyboard: the search for one, and the database /dev/bluetooth/first_keyboard.
 * Full description: doc/internals/bluetooth.md */
#ifndef BLUETOOTH_FIRST_KEYBOARD_H
#define BLUETOOTH_FIRST_KEYBOARD_H

#include "devices/bluetooth.h"
#include "resolver.h"

extern Resource first_keyboard_resource;

/* ---- With bluetooth_lock ---- */

/* The radio came: from now on a keyboard is waited for. */
void first_keyboard_begin(uint64_t now_us);

/* Does what is due. keyboard: there is one. */
void first_keyboard_step(uint64_t now_us, bool keyboard);

/* When that is next needed, or UINT64_MAX. */
uint64_t first_keyboard_due_us(uint64_t now_us);

/* From pairing.c: how a pairing of this one ended, or that a program's worked. address: as it was found. */
void first_keyboard_tried(const BluetoothAddress *address, Error e);

#endif
