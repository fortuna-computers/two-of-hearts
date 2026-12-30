/* Bluetooth control: searching and pairing. A paired keyboard is a device of its own type.
 * Full description: doc/internals/drivers.md */
#ifndef DEVICES_BLUETOOTH_H
#define DEVICES_BLUETOOTH_H

#include "driver.h"

typedef struct {
    uint8_t bytes[6];
    bool random; /* made up by the peer */
} BluetoothAddress;

typedef enum { BLUETOOTH_KEYBOARD, BLUETOOTH_MOUSE, BLUETOOTH_OTHER } BluetoothKind;

/* Something with Bluetooth out there, such as a keyboard. */
typedef struct {
    BluetoothAddress address;
    char name[48]; /* empty if it doesn't say */
    BluetoothKind kind;
    int8_t signal; /* the average of the last second, in dBm, such as -60; 0 if not known */
} BluetoothPeer;

/* What must be kept so that a paired peer connects again. */
typedef struct {
    BluetoothPeer peer; /* its signal means nothing here */
    uint16_t keys_size;
    uint8_t keys[256]; /* only the driver understands them */
} BluetoothPairing;

/* ---- Filled in by the driver ---- */
typedef struct {
    Driver common;
    Error (*set_on)(Device *, bool on);
    Error (*set_paired)(Device *, const BluetoothPairing *list, unsigned count);
    Error (*search)(Device *, unsigned seconds);
    Error (*stop_search)(Device *);
    Error (*pair)(Device *, const BluetoothAddress *, bool number_required);
    Error (*stop_pairing)(Device *);
} BluetoothDriver;

/* ---- Filled in by the module ---- */
typedef struct {
    DeviceEvents common;
    void (*nearby_event)(Device *, const BluetoothPeer *);
    void (*search_ended_event)(Device *);
    void (*type_number_event)(Device *, uint32_t number);
    void (*paired_event)(Device *, Error, const BluetoothPairing *);
    void (*connected_event)(Device *, const BluetoothAddress *, bool connected);
} BluetoothEvents;

/* ---- Calls: from the module to the driver ----
 * The radio starts off. While it is off, all but the first two give ERROR_BAD_REQUEST. */

/* Turns the radio on or off. Off also ends searching and pairing, and disconnects everything. */
static inline Error bluetooth_set_on(Device *d, bool on)
{
    return DEVICE_CALL(BluetoothDriver, d, set_on, (d, on));
}

/* Gives the paired peers, replacing the previous list. The driver connects to them by itself
 * whenever they appear, and disconnects those no longer in the list. */
static inline Error bluetooth_set_paired(Device *d, const BluetoothPairing *list,
                                         unsigned count)
{
    return DEVICE_CALL(BluetoothDriver, d, set_paired, (d, list, count));
}

/* Searches for this many seconds, and returns at once. Ends with one search ended event.
 * ERROR_BAD_REQUEST if a search is running, or if `seconds` is 0. */
static inline Error bluetooth_search(Device *d, unsigned seconds)
{
    return DEVICE_CALL(BluetoothDriver, d, search, (d, seconds));
}

/* Ends the search now. No nearby or search ended event comes for it after this returns.
 * Harmless if there is none. */
static inline Error bluetooth_stop_search(Device *d)
{
    return DEVICE_CALL(BluetoothDriver, d, stop_search, (d));
}

/* Starts pairing with a peer found by a search. Ends with one paired event, within 60 s.
 * One at a time: otherwise ERROR_BAD_REQUEST.
 * With `number_required`, a pairing that ends without the number confirmed is undone: nothing is
 * kept, the peer is disconnected, and no keyboard or mouse appears. Without it, the number is
 * still shown if the peer can type it. */
static inline Error bluetooth_pair(Device *d, const BluetoothAddress *address,
                                   bool number_required)
{
    return DEVICE_CALL(BluetoothDriver, d, pair, (d, address, number_required));
}

/* Gives up pairing. No type number or paired event comes for it after this returns.
 * Harmless if there is none. */
static inline Error bluetooth_stop_pairing(Device *d)
{
    return DEVICE_CALL(BluetoothDriver, d, stop_pairing, (d));
}

/* ---- Events: from the driver to the module, always from a thread ---- */

/* The search found a peer, or learned more about it, such as its name. */
static inline void bluetooth_nearby_event(Device *d, const BluetoothPeer *peer)
{
    DEVICE_EVENT(BluetoothEvents, d, nearby_event, (d, peer));
}

/* The search's time is over. */
static inline void bluetooth_search_ended_event(Device *d)
{
    DEVICE_EVENT(BluetoothEvents, d, search_ended_event, (d));
}

/* Show this number, to be typed on the new keyboard: always 6 digits, with zeros in front.
 * Doesn't come for peers that can't type, such as a mouse. */
static inline void bluetooth_type_number_event(Device *d, uint32_t number)
{
    DEVICE_EVENT(BluetoothEvents, d, type_number_event, (d, number));
}

/* Pairing ended. With OK, `pairing` is what to keep, and the peer is already connected: the
 * module adds it to the list of bluetooth_set_paired. Its address is the peer's permanent one,
 * which may differ from the one it was found with: keep this one. With an error, NULL.
 * ERROR_BLUETOOTH_NOT_PAIRED: a wrong number, or a peer that refused or went away.
 * ERROR_BLUETOOTH_NO_NUMBER: the number was required, and the peer paired only without it. */
static inline void bluetooth_paired_event(Device *d, Error error,
                                          const BluetoothPairing *pairing)
{
    DEVICE_EVENT(BluetoothEvents, d, paired_event, (d, error, pairing));
}

/* A peer of the list connected or disconnected. Its address is the permanent one. For one that is
 * being paired, it may come before the paired event. */
static inline void bluetooth_connected_event(Device *d, const BluetoothAddress *address,
                                             bool connected)
{
    DEVICE_EVENT(BluetoothEvents, d, connected_event, (d, address, connected));
}

#endif
