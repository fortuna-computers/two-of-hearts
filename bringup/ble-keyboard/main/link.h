// The Bluetooth link to one keyboard, through the ESP32-C6: search, connect, pair, forget.
// Each function is for the main task only; it prints what it does and, on a failure, a FAILED line.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "host/ble_hs.h"

typedef enum {
    LINK_READY,             // NimBLE and the C6's controller are in step
    LINK_KEYBOARD_SEEN,     // the first keyboard in pairing mode of a search
    LINK_CONNECTED,         // status
    LINK_DISCONNECTED,      // status: the reason
    LINK_SHOW_NUMBER,       // status: what the pairing asks for, a BLE_SM_IOACT_*
    LINK_PAIRED_AGAIN,      // the keyboard asks for a new pairing though we have its keys
    LINK_ENCRYPTED,         // status; also how a pairing ends
    LINK_UPDATED,           // status: the connection has a new interval, or it was refused
    LINK_REPORT,            // the keyboard sent something: attribute, length, data
} link_event_type_t;

#define LINK_REPORT_MAX 32

// A search, or the wait for a paired keyboard, listens for a tenth of the time. The C6's firmware
// doesn't divide the radio (2.12): one that always listens leaves the Wi-Fi no turn, and its
// connection falls; with a third of the time it holds, but is very slow.
#define LINK_SCAN_INTERVAL BLE_GAP_SCAN_ITVL_MS(300)
#define LINK_SCAN_WINDOW BLE_GAP_SCAN_WIN_MS(30)

typedef struct {
    link_event_type_t type;
    int status;
    uint16_t connection;
    int64_t time;           // microseconds since start
    uint16_t attribute;
    uint16_t length;        // as sent; data has at most LINK_REPORT_MAX of them
    uint8_t data[LINK_REPORT_MAX];
} link_event_t;

typedef struct {
    ble_addr_t address;
    char name[32];          // empty if it told none
} link_keyboard_t;

typedef enum {
    LINK_PAIRED,
    LINK_PAIRING_FAILED,    // worth another try
    LINK_PAIRING_REFUSED,   // the keyboard doesn't accept our terms
    LINK_BROKEN,            // the fault is on our side
} link_pairing_t;

typedef enum {
    LINK_BACK,
    LINK_NOT_BACK,          // the keyboard didn't connect in time
    LINK_BACK_FAILED,       // our side, or the kept keys no longer work
} link_return_t;

// Starts NVS, the event loop and the C6, which must run the right firmware. For who doesn't want
// Bluetooth: link_start() does it too.
bool link_start_c6(void);

// Starts the C6 and NimBLE.
bool link_start(void);

// Removes the keys of every pairing.
bool link_forget_all(void);

// Finds the strongest keyboard in pairing mode.
bool link_search(link_keyboard_t *keyboard);

// Connects to a keyboard just found and pairs. With `number`, asks for a typed number; a keyboard
// that can't type one pairs without it all the same. On success the connection stays, and the
// keyboard's address becomes the permanent one.
link_pairing_t link_pair(link_keyboard_t *keyboard, bool number);

// Finds the keyboard paired before a reset. There must be exactly one.
bool link_paired_keyboard(link_keyboard_t *keyboard);

// Waits until a paired keyboard connects by itself, and encrypts with the kept keys. It never
// pairs. Gives the moment of the connection. The reports that follow wait in the queue.
link_return_t link_await(const link_keyboard_t *keyboard, int timeout_ms, int64_t *connected_at);

// False, with a message, if the keyboard has other keys than those of the first pairing: then it
// was paired again without our asking.
bool link_same_keys(const link_keyboard_t *keyboard);

// The next event, until `deadline`, in microseconds since start. False if none came. A
// disconnection seen here is known to the other functions too.
bool link_wait(link_event_t *event, int64_t deadline);

// Asks for a connection every `interval_us`, a multiple of 1250, of which the keyboard may skip `skips` in a row when it
// has nothing to send. The answer is LINK_UPDATED. From then on the
// keyboard's own requests are refused, until the next connection.
bool link_ask_interval(int interval_us, int skips);

// Prints what was really agreed.
void link_print_interval(void);

// NimBLE's number of the open connection.
uint16_t link_connection(void);

// What a NimBLE status means.
const char *link_status_words(int status);

// Closes the connection, if there is one, and waits for its end.
bool link_disconnect(void);
