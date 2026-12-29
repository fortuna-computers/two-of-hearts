/* Bluetooth LE, over the ESP32-C6: the driver bt (bt.c), NimBLE (bt-nimble.c), and what a search
 * heard (bt-found.c). Nothing here has NimBLE's types.
 * Full description: doc/internals/nano.md "Bluetooth" */
#ifndef BT_H
#define BT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "devices/bluetooth.h"

extern BluetoothDriver bt_driver;

/* Once, before drivers_start. */
void bt_init(void);

/* The driver c6 calls it when c6_ready() becomes true. */
void bt_c6_ready(void);

/* ---- bt-found.c: the peers of one search, put together from the pieces that they send. For one
 * thread at a time ---- */

/* One advertisement, or one answer to our question for more. */
#define BT_PIECE_MAX 31
typedef struct {
    BluetoothAddress address;
    int8_t signal; /* 0: not measured */
    uint8_t size;
    uint8_t data[BT_PIECE_MAX];
} BtPiece;

/* Forgets all, for a new search. */
void bt_found_clear(void);

/* True if the module should hear of this peer now, as *peer says. */
bool bt_found_add(const BtPiece *piece, uint64_t now_us, BluetoothPeer *peer);

/* At most size - 1 bytes of the text, and only whole characters of UTF-8. */
void bt_copy_name(char *to, size_t size, const uint8_t *from, size_t length);

/* ---- bt-nimble.c: only for the thread bt, never with a lock held, since some wait seconds for the
 * C6. Those that return a bool have logged why it is false ---- */

typedef struct {
    enum { BT_READY, BT_HEARD } what;
    int status;    /* BT_READY: 0, or NimBLE's error */
    BtPiece piece; /* BT_HEARD */
} BtEvent;

void bt_nimble_init(void);

/* The radio is on after the event BT_READY, about a second later. The events wake this thread.
 * After false nothing is left to stop. */
bool bt_nimble_start(void);

/* After false NimBLE can never be started again. No event comes after it, in both cases. */
bool bt_nimble_stop(void);

bool bt_nimble_search(bool on);

/* False if there is none. *lost: the advertisements that found the queue full, since the start of
 * the computer. */
bool bt_nimble_event(BtEvent *event, unsigned *lost);

#endif
