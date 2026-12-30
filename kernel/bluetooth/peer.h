/* What the lists `nearby` and `paired` have in common: a peer's address as a key, and its values.
 * Full description: doc/internals/bluetooth.md */
#ifndef BLUETOOTH_PEER_H
#define BLUETOOTH_PEER_H

#include "devices/bluetooth.h"

#define PEER_KEY_SIZE 18 /* "C4:12:F5:0A:33:01" and the final zero */

/* Of each BluetoothKind; ends with NULL. */
extern const char *const peer_kind_names[];

void peer_write_key(const BluetoothAddress *address, char key[PEER_KEY_SIZE]);

/* An address, in capitals or not, and nothing after it. */
bool peer_is_key(const char *key);

/* Is `key`, such as "C4:12:F5:0A:33:01/name", this address or something inside it? *field is then "name", or "" for
 * all of it. */
bool peer_key_matches(const char *key, const char *address, const char **field);

bool peer_same_address(const BluetoothAddress *a, const BluetoothAddress *b);

/* What isn't UTF-8 becomes "": it comes from outside, and is shown and kept. */
void peer_check_name(BluetoothPeer *peer);

#endif
