/* What the files of the module bluetooth share.
 * Full description: doc/internals/bluetooth.md */
#ifndef BLUETOOTH_INTERNAL_H
#define BLUETOOTH_INTERNAL_H

#include "platform.h"

/* Covers all the state of the module. Never held during a call to the driver or to the NVRAM: the driver sends its
 * events with its own lock held, and they take this one. */
extern Lock bluetooth_lock;

/* The thread, which makes every call to the driver and to the NVRAM, looks at what changed. With any lock held. */
void bluetooth_wake(void);

/* With bluetooth_lock. Is the radio on, and should it be? */
bool bluetooth_radio_is_on(void);

/* With bluetooth_lock. The setting on. */
bool bluetooth_radio_is_wanted(void);

/* With bluetooth_lock. The setting pair_without_number. */
bool bluetooth_pairs_without_number(void);

#endif
