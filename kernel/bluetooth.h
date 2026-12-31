/* The module bluetooth, for the rest of the kernel. All else is in /dev/bluetooth.
 * Full description: doc/internals/bluetooth.md */
#ifndef BLUETOOTH_H
#define BLUETOOTH_H

#include <stdbool.h>
#include <stddef.h>

/* What a computer without a keyboard says, from the values of /dev/bluetooth/first_keyboard: 160 bytes are enough.
 * Empty in the state "wait". "done": that a keyboard connected, which is only true if there is one. name, number: NULL
 * or "" if there is none. */
void bluetooth_first_message(const char *state, const char *name, const char *number, bool paired_too, char *text,
                             size_t size);

#endif
