/* base2h: what the databases of /dev/bluetooth share: doc/internals/bluetooth.md. */
#ifndef BASE2H_BLUETOOTH_ENTRY_H
#define BASE2H_BLUETOOTH_ENTRY_H

#include <stdbool.h>
#include <stddef.h>

#include "../res2h/res2h.h"

#define BLUETOOTH_NEARBY "/dev/bluetooth/nearby"
#define BLUETOOTH_PAIRED "/dev/bluetooth/paired"

#define BLUETOOTH_ADDRESS_SIZE 18
#define BLUETOOTH_KEY_SIZE (BLUETOOTH_ADDRESS_SIZE + sizeof "/signal") /* the longest field */

/* The key of the entry: the address in capitals, as a subscription needs it. False: it isn't an address. */
bool bluetooth_address_key(const char *address, char key[BLUETOOTH_ADDRESS_SIZE]);

/* A text value of the entry; "" after an error. One that doesn't fit is cut. */
Error bluetooth_text(Database *db, const char *key, const char *field, char *text, size_t size);

#endif
