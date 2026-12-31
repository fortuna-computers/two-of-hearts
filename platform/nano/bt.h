/* Bluetooth LE, over the ESP32-C6: the driver bt (bt.c), one pairing (bt-pairing.c), the paired peers
 * (bt-paired.c), what a search heard (bt-found.c), and NimBLE: its start and searches (bt-nimble.c), its
 * connections and keys (bt-link.c), and its requests to a peer (bt-gatt.c). What the keyboards and mice are
 * and send is in bt-hid.c, and the driver on top of it is bt_keyboard (bt-keyboard.c). Nothing here has
 * NimBLE's types, so all but its three files are also built and tested on the PC.
 * Full description: doc/internals/nano.md "Bluetooth" */
#ifndef BT_H
#define BT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "devices/bluetooth.h"
#include "devices/keyboard.h"

extern BluetoothDriver bt_driver;
extern KeyboardDriver bt_keyboard_driver;

/* Once, before drivers_start. */
void bt_init(void);
void bt_keyboard_init(void);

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

/* Forgets all, when the radio goes off. */
void bt_found_clear(void);

/* A new search: each peer is reported again. Those of earlier searches can still be paired. */
void bt_found_begin(void);

/* False if no search has reported this address since bt_found_clear. */
bool bt_found_get(const BluetoothAddress *address, BluetoothPeer *peer);

/* True if the module should hear of this peer now, as *peer says. */
bool bt_found_add(const BtPiece *piece, uint64_t now_us, BluetoothPeer *peer);

/* At most size - 1 bytes of the text, and only whole characters of UTF-8. */
void bt_copy_name(char *to, size_t size, const uint8_t *from, size_t length);

bool bt_same_address(const BluetoothAddress *a, const BluetoothAddress *b);

/* ---- bt-nimble.c and bt-link.c: only for the thread bt, never with a lock held, since some wait
 * seconds for the C6. Those that return a bool have logged why it is false ---- */

#define BT_PAIRED_MAX 8    /* CONFIG_BT_NIMBLE_MAX_BONDS */
#define BT_CONNECTED_MAX 4 /* CONFIG_BT_NIMBLE_MAX_CONNECTIONS */

/* NimBLE's number of a connection. */
typedef uint16_t BtLink;
#define BT_NO_LINK 0xFFFF

typedef struct {
    enum {
        BT_READY,
        BT_HEARD,
        BT_SEARCH_BROKEN, /* NimBLE ended a search by itself */
        BT_CONNECTED,     /* or not: what bt_link_connect or bt_link_wait began has ended */
        BT_DISCONNECTED,  /* maybe of a link that never was told as connected */
        BT_ASKS_NUMBER,   /* a number must be shown; if status isn't 0, something else is asked for */
        BT_ENCRYPTED,     /* or not */
    } what;
    int status;       /* 0, or NimBLE's error: bt_link_words */
    BtLink link;      /* the last four */
    bool key_missing; /* BT_ENCRYPTED: the peer has lost its key */
    BtPiece piece;    /* BT_HEARD */
} BtEvent;

void bt_nimble_init(void);

/* The radio is on after the event BT_READY, about a second later. The events wake this thread.
 * After false nothing is left to stop. */
bool bt_nimble_start(void);

/* After false NimBLE can never be started again. No event comes after it, in both cases. All that is
 * connected is disconnected, and the keys are forgotten. */
bool bt_nimble_stop(void);

/* Only one at a time: a search, or something that bt_link_connect or bt_link_wait began. */
bool bt_nimble_search(bool on);

/* False if there is none. *lost: the advertisements that found the queue full, since the start of
 * the computer. */
bool bt_nimble_event(BtEvent *event, unsigned *lost);

/* For bt-link.c. Listening for 30 ms of every 300, in units of 0.625 ms: all the time, NimBLE's default,
 * makes the Wi-Fi's connection fall. */
#define BT_LISTEN_EVERY 480
#define BT_LISTEN_FOR 48
void bt_nimble_post(const BtEvent *event);
uint8_t bt_nimble_address_type(void);

/* From NimBLE's form. */
BluetoothAddress bt_link_address(uint8_t type, const uint8_t bytes[6]);

/* A text for a status. */
const char *bt_link_words(int status);

/* Each ends with one event BT_CONNECTED, or with a BT_DISCONNECTED of a link not known yet. False: it
 * didn't begin. bt_link_wait waits for ever, for the first of these. */
bool bt_link_connect(const BluetoothAddress *address, uint32_t limit_ms);
bool bt_link_wait(const BluetoothAddress *addresses, unsigned count);
/* Ends it sooner. It may still connect. */
bool bt_link_stop_waiting(void);

/* Pairs, or if NimBLE has the peer's keys, uses them. Ends with BT_ENCRYPTED or BT_DISCONNECTED. */
bool bt_link_encrypt(BtLink link);
bool bt_link_give_number(BtLink link, uint32_t number);
/* Ends with BT_DISCONNECTED. True also if it is already gone. */
bool bt_link_disconnect(BtLink link);
/* The peer's permanent address, if it is known. False, with nothing logged: it is gone. */
bool bt_link_look(BtLink link, BluetoothAddress *address, bool *number_confirmed);
/* 0: not known. */
int bt_link_signal(BtLink link);

/* NimBLE's list of keys. These end a search or a wait, so there must be none. */
unsigned bt_link_keys_list(BluetoothAddress addresses[BT_PAIRED_MAX]);
void bt_link_keys_forget(const BluetoothAddress *address); /* harmless if there are none. Doesn't disconnect */
bool bt_link_keys_add(const BluetoothPairing *pairing);    /* or replaces them. There must be room */
/* NimBLE has these. *others becomes true if it has others for this address. */
bool bt_link_keys_are(const BluetoothPairing *pairing, bool *others);
/* Fills in keys and keys_size, for the address in pairing->peer. */
bool bt_link_keys_get(BluetoothPairing *pairing);
/* Were they made by this version of bt_link_keys_get, for this address? Any thread, with any lock. */
bool bt_link_keys_good(const BluetoothPairing *pairing);

/* ---- bt-gatt.c: requests to a connected peer, only for the thread bt-hid, never with a lock held. NimBLE
 * waits 30 s for an answer, and then ends the connection ---- */

typedef enum {
    BT_ANSWERED,
    BT_GONE,    /* the connection fell */
    BT_SILENT,  /* no answer. It has been logged, as the next one */
    BT_REFUSED, /* or the answer can't be used */
} BtAnswer;

typedef struct {
    uint16_t kind;  /* its number in the standard, or 0 */
    uint16_t value; /* the attribute to read or write, which its reports come from too */
    uint16_t last;  /* its last attribute */
    uint8_t properties;
    /* From bt_gatt_find_descriptors; 0: it has none. */
    uint16_t reference;           /* says the number and type of a report */
    uint16_t notification_switch; /* 1 there: the reports come */
} BtCharacteristic;
#define BT_WRITE_ANSWERED 0x08 /* of the properties */

void bt_gatt_init(void);
BtAnswer bt_gatt_ask_long_messages(BtLink link);
/* *count is 0 if there is no such service. */
BtAnswer bt_gatt_list(BtLink link, uint16_t service, BtCharacteristic *list, unsigned max, unsigned *count);
BtAnswer bt_gatt_find_descriptors(BtLink link, BtCharacteristic *c);
BtAnswer bt_gatt_read(BtLink link, uint16_t attribute, void *buffer, size_t size, size_t *length);
/* Without `answered`, it doesn't wait. */
BtAnswer bt_gatt_write(BtLink link, uint16_t attribute, const void *data, size_t length, bool answered);

/* From other threads. A request to that connection, or to any with BT_NO_LINK, ends with BT_GONE. */
void bt_gatt_end(BtLink link);
/* For bt-nimble.c. After false NimBLE isn't called from here. */
void bt_gatt_allow(bool allow);

/* ---- bt-hid.c: the connected keyboards and mice, read in the thread bt-hid ---- */

/* One connection of a peer. Never 0, and never used again for another one. */
typedef unsigned BtHid;
typedef enum { BT_KEYBOARD, BT_MOUSE } BtHidKind; /* a peer may be both */

/* For bt.c. The thread is there while the driver bt is started. bt_hid_stop: without bt_lock, and with all
 * peers disconnected. */
void bt_hid_init(void);
bool bt_hid_start(void);
void bt_hid_stop(void);

/* For bt-paired.c, with bt_lock: a peer connected, encrypted, or it went. */
void bt_hid_connected(BtLink link, const char *name);
void bt_hid_disconnected(BtLink link);

/* In the thread nimble_host: a report came. */
void bt_hid_report(BtLink link, uint16_t attribute, const uint8_t *report, size_t length);

/* For the drivers on top, with the lock that bt_keyboard_came takes: calls it for each one there. The
 * description of the reports is valid until bt_keyboard_gone returns. */
typedef void BtHidCall(BtHid hid, const char *name, const uint8_t *description, size_t length);
void bt_hid_each(BtHidKind kind, BtHidCall *call);

/* The sum of the LIGHT_ values. Ends within 6 s. */
Error bt_set_lights(BtHid hid, unsigned lights);

/* ---- bt-keyboard.c, called by bt-hid.c. Without effect while the driver is stopped ---- */

/* In the thread bt-hid. */
BtHidCall bt_keyboard_came;
void bt_keyboard_gone(BtHid hid);
/* In the thread nimble_host, which mustn't wait. The report is without its number. */
void bt_keyboard_report(BtHid hid, uint8_t number, const uint8_t *report, size_t length);

/* ---- bt.c, for the others ---- */

/* The thread bt looks again. With bt_lock. */
void bt_wake(void);

/* Covers bt.c, bt-pairing.c and bt-paired.c. Held during the events, and never during a call of the section above
 * other than bt_nimble_event: what makes one releases it meanwhile, so what the module's calls
 * change may be different after it. */
extern Lock bt_lock;

/* The driver gives up, until it is restarted. */
void bt_ask_restart(void);

/* ---- bt-pairing.c. All with bt_lock; those marked T only in the thread bt, and most release it ---- */

/* For the calls of the driver. False if one is running. */
bool bt_pairing_start(const BluetoothPeer *peer, bool number_required);
void bt_pairing_stop(void);

/* The radio has something to do for a pairing, maybe only the end of one that was stopped. */
bool bt_pairing_is_busy(void);
/* T. Only while it is busy and the radio does nothing else. True: something changed. */
bool bt_pairing_follow(Device *d);
/* T. An event of a link that isn't one of bt-paired.c's, while it is busy. */
void bt_pairing_event(Device *d, const BtEvent *event);
/* T. Something is due then, or UINT64_MAX. */
uint64_t bt_pairing_due_us(void);
void bt_pairing_radio_off(void);

/* ---- bt-paired.c: the paired peers and their connections. As bt-pairing.c ---- */

Error bt_paired_set(const BluetoothPairing *list, unsigned count);
/* The driver stopped. */
void bt_paired_clear(void);
bool bt_paired_is_connected(const BluetoothAddress *address);
unsigned bt_paired_links(void); /* how many connections */
void bt_paired_disconnect_all(void);

/* T. Ends the connections that must end, and reads the signals. True: something changed. */
bool bt_paired_follow_links(void);
/* NimBLE's keys must be made as the list says: T. bt_paired_write_keys does it, while the radio does nothing
 * else. */
bool bt_paired_keys_differ(void);
void bt_paired_write_keys(void);
void bt_paired_check_keys(void); /* T. They may differ */

/* Those that may come back now: they aren't connected, and their keys are good. */
unsigned bt_paired_awaited(BluetoothAddress addresses[BT_PAIRED_MAX]);
/* T. One of them connected, or couldn't. */
void bt_paired_link(BtLink link);
void bt_paired_link_failed(int status);
/* T. The new peer is in the list until the next bt_paired_set, and connected. */
bool bt_paired_add(Device *d, const BluetoothPairing *pairing, BtLink link);
/* T. True if the event was for one of its connections. */
bool bt_paired_event(Device *d, const BtEvent *event);
/* For bt-hid.c: the peer was read, or couldn't be. Then it is disconnected, and after the third time in a row
 * no longer waited for, until the next bt_paired_set. */
void bt_paired_was_read(BtLink link, bool good);
/* T. When to look at it again, or UINT64_MAX. */
uint64_t bt_paired_due_us(void);
/* d: NULL while the driver stops, when no events are sent. */
void bt_paired_radio_off(Device *d);

/* For the values of the part. */
typedef struct BtPaired BtPaired;
struct BtPaired {
    BtPaired *next;
    BluetoothPairing pairing;
    enum { UNCHECKED, PRESENT, ABSENT, BAD } keys; /* in NimBLE. BAD: it can't take them */
    bool lost;      /* the peer has lost its key, so it must be paired again */
    unsigned unread; /* how often in a row it couldn't be read */
    bool connected; /* and encrypted. As its connection says, for the values */
    int signal;     /* dBm; 0: not known */
};
extern BtPaired *bt_paired_first;
extern const Value bt_paired_values[];

#endif
