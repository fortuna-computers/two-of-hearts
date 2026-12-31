/* The search, what it found, and the database /dev/bluetooth/nearby.
 * Full description: doc/internals/bluetooth.md */
#ifndef BLUETOOTH_NEARBY_H
#define BLUETOOTH_NEARBY_H

#include "devices/bluetooth.h"
#include "resolver.h"
#include "value.h"

#define NEARBY_MAX 64
#define CLOSE_SIGNAL (-60)               /* dBm: this strong or more is close to the computer */
#define NEARBY_SILENCE_US (10 * 1000000) /* then it is gone */

/* For the part: the first of the list, and the rows of each. With bluetooth_lock. */
typedef struct Nearby Nearby;
extern Nearby *nearby_peers_first;
extern const Value nearby_peers_values[];
extern bool nearby_peers_searching;

extern Resource nearby_peers_resource;

/* Its first user came: the search begins. Its close ends it. */
void nearby_peers_opened(void);

/* ---- For the thread, without bluetooth_lock ---- */

/* Makes the driver search, or not. Only with the radio on, between device_begin and device_end. */
Error nearby_peers_follow(Device *d);

/* ---- With bluetooth_lock ---- */

/* False: there is none with this address. */
bool nearby_peers_find(const char *key, BluetoothPeer *peer);

/* The start without a keyboard searches too, or no longer. */
void nearby_peers_search_for_start(bool search);

/* The keyboard with the strongest signal, of those found by found_by_us that may be taken. False: there is none. */
bool nearby_peers_strongest_keyboard(uint64_t found_by_us, bool (*may_take)(const BluetoothPeer *),
                                     BluetoothPeer *peer);

bool nearby_peers_is_close(const BluetoothPeer *peer);

/* From the driver's events. */
void nearby_peers_found(const BluetoothPeer *peer, uint64_t now_us);
void nearby_peers_search_ended(void);

/* The radio went off, or the driver away: nothing is searched, and nothing is there. */
void nearby_peers_radio_off(void);

/* During a pairing nothing is searched, so silence means nothing. */
void nearby_peers_pause(uint64_t now_us);
void nearby_peers_resume(uint64_t now_us);

/* Takes out who has been silent for too long. */
void nearby_peers_check_time(uint64_t now_us);

/* When that is next needed, or UINT64_MAX. */
uint64_t nearby_peers_due_us(void);

#endif
