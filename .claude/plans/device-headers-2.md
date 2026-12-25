# Device types: sound, network, Wi-Fi, Bluetooth, RTC, NVRAM, I2C (5.2c)

**Goal:** the other headers in `kernel/devices/`. After 5.2b, which sets the pattern: read its headers and `test/kernel/devices.c` first. Used from 6.6 on.

## Decisions

What each call does and why: `design.md` "Sound", "Network", "Wi-Fi control and Bluetooth control", "RTC, NVRAM and I2C bus", and the decisions named there.

Where a section gives no structs, write them as in 5.2b's headers: `XDriver` with one field per call, `XEvents` with one per event.

## `sound.h`

Approved by Andre; the comments go in the header as they are.

```c
typedef struct {
    unsigned rate;                /* samples per second: 48,000 on the Nano */
    unsigned channels;            /* 1 or 2; 1 on the Nano */
    unsigned piece_samples;       /* samples in a piece, per channel: 240 on the Nano (5 ms) */
    unsigned pieces;              /* how many pieces the driver holds: 6 on the Nano (30 ms) */
} SoundInfo;

/* ---- Filled in by the driver ---- */
typedef struct {
    Driver common;
    Error (*describe)(Device *, SoundInfo *);
    Error (*set_playing)(Device *, bool playing);
    Error (*play)(Device *, const int16_t *piece);
    Error (*set_volume)(Device *, unsigned volume);
} SoundDriver;

/* ---- Filled in by the module ---- */
typedef struct {
    DeviceEvents common;
    void (*finished_event)(Device *);
    void (*gap_event)(Device *, unsigned samples);
    void (*volume_changed_event)(Device *, unsigned volume);
} SoundEvents;

/* ---- Calls: from the module to the driver ---- */

/* Gets the format the device wants. It never changes while the device exists. */
Error sound_describe(Device *, SoundInfo *);

/* Starts or stops playing, and switches the speaker's amplifier on or off. Stopping is
   immediate: pieces not played yet are dropped, each with its sound_finished_event. */
Error sound_set_playing(Device *, bool playing);

/* Hands over the next piece, and returns at once. A piece has piece_samples samples per
   channel; with 2 channels, left and right alternate. It must stay untouched until its
   sound_finished_event. ERROR_BAD_REQUEST if not playing, or if the driver already holds
   all the pieces it can. */
Error sound_play(Device *, const int16_t *piece);

/* Sets the volume, from 0 (silent) to 100. Works also while not playing. */
Error sound_set_volume(Device *, unsigned volume);

/* ---- Events: from the driver to the module ---- */

/* Possibly in an interrupt. The oldest piece has ended, and its memory is free again. Comes
   exactly once for each piece accepted, in order, unless the device goes away. */
void sound_finished_event(Device *);

/* Possibly in an interrupt. No piece was ready in time, so this many samples of silence were
   played instead. */
void sound_gap_event(Device *, unsigned samples);

/* From a thread. A button or knob on the device changed the volume. Not sent for
   sound_set_volume. */
void sound_volume_changed_event(Device *, unsigned volume);
```

## `network.h`

Approved by Andre; the comments go in the header as they are. `NetworkDriver` has one field for each call, `NetworkEvents` one for each event, named as in the other headers.

```c
typedef struct {
    bool v6;
    uint8_t bytes[16];                /* the first 4 are used in IPv4 */
    uint16_t port;                    /* 0 where a port makes no sense */
} NetworkAddress;

typedef struct NetworkConnection NetworkConnection;    /* the driver's own: TCP, TCP server or UDP */

typedef struct {
    char name[16];                    /* "wifi", "ethernet" */
    bool connected;
    bool automatic;                   /* gets its addresses from the network (DHCP) */
    NetworkAddress address, gateway, name_server;
    uint8_t prefix;                   /* size of the local network: 24 is 255.255.255.0 */
} NetworkInterface;

typedef enum { NETWORK_KEEPALIVE, NETWORK_NO_DELAY } NetworkOption;   /* both 0 or 1 */

/* ---- Calls: from the module to the driver ----
   None waits for the network, and none may be made from inside an event. `owner` is the
   module's own pointer, given back in each event, so that it knows which connection, search
   or ping the event is about. `out` is filled in before any event for that connection.
   Too many connections: ERROR_NO_MEMORY. If the device goes away, its connections go with it:
   the module doesn't close them. */

/* Looks up the addresses of a name. The answer is an event. Each search needs its own owner. */
Error network_find_address(Device *, const char *name, void *owner);

/* Optional. The same, for the name of an address. */
Error network_find_name(Device *, const NetworkAddress *, void *owner);

/* Sends one ping with `size` bytes of data. The answer is an event. Repeating it, counting
   and giving up after a while belong to the module or the program. Each needs its own owner. */
Error network_ping(Device *, const NetworkAddress *to, unsigned size, void *owner);

/* Gives up a search or a ping. No event comes for it after this returns. */
Error network_cancel(Device *, void *owner);

/* Starts a TCP connection. Ends with a connected event or a failed event. Until then, sending
   and receiving give ERROR_NETWORK_TRY_LATER. */
Error network_connect(Device *, const NetworkAddress *to, void *owner, NetworkConnection **out);

/* Waits for visitors on a TCP port. ERROR_NETWORK_PORT_IN_USE, but not because of an old
   connection of a server that ended a moment ago. */
Error network_serve(Device *, uint16_t port, void *owner, NetworkConnection **out);

/* Accepts the next visitor of a server: `out` is its connection, `from` who it is.
   ERROR_NETWORK_TRY_LATER if there is none. */
Error network_accept(Device *, NetworkConnection *server, void *owner,
                     NetworkConnection **out, NetworkAddress *from);

/* Opens a UDP port, for sending (also to the whole local network) and receiving.
   Port 0: any free one. */
Error network_open_udp(Device *, uint16_t port, void *owner, NetworkConnection **out);

/* TCP. Sends or receives as much as is possible now; `sent` and `got` say how much.
   ERROR_NETWORK_TRY_LATER if that is nothing. Receiving gives OK with `got` 0 when the
   other side has ended. */
Error network_send(Device *, NetworkConnection *, const void *from, size_t size, size_t *sent);
Error network_receive(Device *, NetworkConnection *, void *to, size_t size, size_t *got);

/* UDP. Sends or receives one whole message. If it doesn't fit in `size`, the rest is lost
   and `got` has its real size. ERROR_NETWORK_TRY_LATER as above. */
Error network_send_to(Device *, NetworkConnection *, const NetworkAddress *to,
                      const void *from, size_t size);
Error network_receive_from(Device *, NetworkConnection *, NetworkAddress *from,
                           void *to, size_t size, size_t *got);

/* TCP: "I have nothing more to send". Receiving goes on. */
Error network_end_sending(Device *, NetworkConnection *);

/* Ends any connection or server, and returns at once. What was already accepted for sending is
   still sent; what wasn't read yet is lost. No event comes for it after this returns, and the
   NetworkConnection is no longer valid. */
Error network_close(Device *, NetworkConnection *);

/* This side's address and port. */
Error network_local_address(Device *, NetworkConnection *, NetworkAddress *out);

Error network_set_option(Device *, NetworkConnection *, NetworkOption, int value);
Error network_get_option(Device *, NetworkConnection *, NetworkOption, int *value);

/* Lists the interfaces. Fills at most `size` entries; `count` gets how many exist. */
Error network_interfaces(Device *, NetworkInterface *list, unsigned size, unsigned *count);

/* Changes the addresses of the interface with this name, or makes them automatic. */
Error network_set_interface(Device *, const NetworkInterface *);

/* ---- Events: from the driver to the module, always from a thread ---- */

/* A search ended. With an error, the list is empty or the name is NULL. Both are valid only
   during the event. */
void network_address_found_event(Device *, void *owner, Error, const NetworkAddress *list, unsigned count);
void network_name_found_event(Device *, void *owner, Error, const char *name);

/* The answer to a ping arrived, after this many microseconds. With an error, such as
   ERROR_NETWORK_UNREACHABLE, nobody could be reached. If no answer ever comes, neither does
   this event. */
void network_ping_event(Device *, void *owner, Error, uint32_t microseconds);

/* The TCP connection is open. */
void network_connected_event(Device *, void *owner);

/* The next three come for the first visitor or data, and whenever there may be something new
   after a call answered ERROR_NETWORK_TRY_LATER. They can be a false alarm: the call then
   answers ERROR_NETWORK_TRY_LATER again. The other side's end counts as data. */
void network_visitor_event(Device *, void *owner);        /* call network_accept */
void network_data_event(Device *, void *owner);           /* call network_receive or _receive_from */
void network_room_event(Device *, void *owner);           /* there is room to send again */

/* A TCP connection broke, or couldn't be opened; only network_close is left. A computer that
   refuses gives ERROR_NETWORK_REFUSED. Never comes for UDP. */
void network_failed_event(Device *, void *owner, Error);

/* An interface was connected, disconnected or got another address. */
void network_interfaces_changed_event(Device *);
```

Errors added to the list: `ERROR_NETWORK_` and `TRY_LATER`, `PORT_IN_USE`, `REFUSED`, `NOT_FOUND`, `UNREACHABLE`, `CONNECTION_LOST`.

For the drivers (from the sources of IDF 6.1.1, not run): lwIP says "connection reset" for a refused connection; its `getnameinfo` is declared without an implementation found, so `find_name` stays NULL at first; `recvmsg` returns a message's real size; `ping_sock.c` has a ping; 10 sockets by default (`LWIP_MAX_SOCKETS`). On Linux: ping works without root (`SOCK_DGRAM` with `IPPROTO_ICMP`, tried), a server's port needs `SO_REUSEADDR`, sending to the whole local network `SO_BROADCAST`.

## `wifi.h`

Approved by Andre; the comments go in the header as they are. `WifiDriver` and `WifiEvents` have one field for each call and event.

```c
typedef struct {
    char name[33];
    int signal;                       /* in dBm: -40 is strong, -90 almost nothing */
    bool needs_password;
} WifiNetwork;

/* ---- Calls: from the module to the driver ----
   The radio starts off. While it is off, all but the first two give ERROR_BAD_REQUEST. */

/* Turns the radio on or off. Off also ends the search and leaves the network. */
Error wifi_set_on(Device *, bool on);

/* Sets the country, which decides the channels allowed: two letters, such as "BR".
   ERROR_BAD_REQUEST while the radio is on. */
Error wifi_set_country(Device *, const char *code);

/* Searches for this many seconds, and returns at once. Ends with one search ended event.
   ERROR_BAD_REQUEST if a search is running, or if `seconds` is 0. */
Error wifi_search(Device *, unsigned seconds);

/* Ends the search now. No nearby or search ended event comes for it after this returns.
   Harmless if there is none. */
Error wifi_stop_search(Device *);

/* Joins a network, leaving the present one, and returns at once. Ends with one joined event.
   `password` is NULL if there is none. It doesn't need to have been found by a search. */
Error wifi_join(Device *, const char *name, const char *password);

/* Leaves the network, or gives up joining. No joined or dropped event comes for it after this. */
Error wifi_leave(Device *);

/* The present signal of the joined network. ERROR_BAD_REQUEST if there is none. */
Error wifi_signal(Device *, int *signal);

/* ---- Events: from the driver to the module, always from a thread ---- */

/* The search found a network, or found it again, perhaps with another signal. One event for
   all the access points with the same name, with the strongest signal. */
void wifi_nearby_event(Device *, const WifiNetwork *);

/* The time is over. Every network in range was reported at least once, if the time was enough
   for all channels (about 3 seconds). */
void wifi_search_ended_event(Device *);

/* Joining ended: OK, ERROR_WIFI_WRONG_PASSWORD or ERROR_WIFI_NOT_IN_RANGE. Comes within 30 s.
   The address comes later, with network_interfaces_changed_event. */
void wifi_joined_event(Device *, Error);

/* The connection was lost. The driver doesn't try again: the module decides when. */
void wifi_dropped_event(Device *);
```

The 3 seconds are an estimate; 2.4b2 can measure it on the board.

## `bluetooth.h`

Approved by Andre; the comments go in the header as they are. `BluetoothDriver` and `BluetoothEvents` have one field for each call and event.

```c
typedef struct { uint8_t bytes[6]; bool random; } BluetoothAddress;    /* random: made up by the peer */
typedef enum { BLUETOOTH_KEYBOARD, BLUETOOTH_MOUSE, BLUETOOTH_OTHER } BluetoothKind;

/* Something with Bluetooth out there, such as a keyboard. */
typedef struct {
    BluetoothAddress address;
    char name[48];                    /* empty if it doesn't say */
    BluetoothKind kind;
} BluetoothPeer;

/* What must be kept so that a paired peer connects again. */
typedef struct {
    BluetoothPeer peer;
    uint16_t keys_size;
    uint8_t keys[256];                /* only the driver understands them */
} BluetoothPairing;

/* ---- Calls: from the module to the driver ----
   The radio starts off. While it is off, all but the first two give ERROR_BAD_REQUEST. */

/* Turns the radio on or off. Off also ends searching and pairing, and disconnects everything. */
Error bluetooth_set_on(Device *, bool on);

/* Gives the paired peers, replacing the previous list. The driver connects to them by itself
   whenever they appear, and disconnects those no longer in the list. */
Error bluetooth_set_paired(Device *, const BluetoothPairing *list, unsigned count);

/* Searches for this many seconds, and returns at once. Ends with one search ended event.
   ERROR_BAD_REQUEST if a search is running, or if `seconds` is 0. */
Error bluetooth_search(Device *, unsigned seconds);

/* Ends the search now. No nearby or search ended event comes for it after this returns.
   Harmless if there is none. */
Error bluetooth_stop_search(Device *);

/* Starts pairing with a peer found by a search. Ends with one paired event, within 60 s.
   One at a time: otherwise ERROR_BAD_REQUEST. */
Error bluetooth_pair(Device *, const BluetoothAddress *);

/* Gives up pairing. No type number or paired event comes for it after this returns.
   Harmless if there is none. */
Error bluetooth_stop_pairing(Device *);

/* ---- Events: from the driver to the module, always from a thread ---- */

/* The search found a peer, or learned more about it, such as its name. */
void bluetooth_nearby_event(Device *, const BluetoothPeer *);

/* The search's time is over. */
void bluetooth_search_ended_event(Device *);

/* Show this number, to be typed on the new keyboard: always 6 digits, with zeros in front.
   Doesn't come for peers that can't type, such as a mouse. */
void bluetooth_type_number_event(Device *, uint32_t number);

/* Pairing ended. With OK, `pairing` is what to keep, and the peer is already connected: the
   module adds it to the list of bluetooth_set_paired. With an error, NULL.
   ERROR_BLUETOOTH_NOT_PAIRED: a wrong number, or a peer that refused or went away. */
void bluetooth_paired_event(Device *, Error, const BluetoothPairing *);
```

A paired keyboard that connects is announced with `device_add` by its own driver. NimBLE's keys fit: two `struct ble_store_value_sec` (`ble_store.h`), under 90 bytes each.

## `rtc.h`, `nvram.h`, `i2c.h`

Approved by Andre; the comments go in the headers as they are. None has events of its own: `RtcEvents`, `NvramEvents` and `I2cEvents` have only `common`.

```c
/* ======== rtc.h ======== */

/* Reads the time, in UTC: microseconds since 1970. `trusted` is false if the clock may have
   lost it, as after a power cut without a battery. Some clocks only count whole seconds. */
Error rtc_read(Device *, int64_t *utc_us, bool *trusted);

/* Sets the time. From then on it is trusted. */
Error rtc_set(Device *, int64_t utc_us);


/* ======== nvram.h ======== */

enum { NVRAM_NAME_MAX = 15, NVRAM_VALUE_MAX = 4096 };        /* characters; bytes */

/* Gets a value. `got` is its real size; if that is more than `size`, nothing is copied and it
   returns ERROR_BAD_REQUEST. ERROR_NVRAM_NO_VALUE if there is none with this name. */
Error nvram_get(Device *, const char *name, void *to, size_t size, size_t *got);

/* Saves a value of 1 to NVRAM_VALUE_MAX bytes, replacing the old one. After OK it survives
   a power cut; a power cut before that leaves the old value or the new one, never a mix.
   ERROR_NVRAM_FULL. */
Error nvram_set(Device *, const char *name, const void *from, size_t size);

/* Removes a value. ERROR_NVRAM_NO_VALUE if there is none. */
Error nvram_remove(Device *, const char *name);


/* ======== i2c.h ======== */

enum { I2C_SIZE_MAX = 4096 };

/* One exchange with the chip at `address` (7 bits, without the read/write bit): sends
   `out_size` bytes, then receives `in_size`, without letting anyone in between. A size of 0
   leaves that half out; with both 0, it only asks whether someone is there.
   ERROR_I2C_NOBODY if no chip answers at this address, or if it refuses a byte. */
Error i2c_exchange(Device *, uint8_t address, const void *out, size_t out_size,
                   void *in, size_t in_size);
```

15 characters is the limit of NVS, IDF's store. `ERROR_I2C_NOBODY` causes no restart, since the bus works; a stuck bus is `ERROR_NO_ANSWER`.

## Steps

1. The seven headers. Their errors go in the list in `kernel/driver.h`, each with its text in `error_text`.
2. `test/kernel/devices.c` gets the seven types (split it if it passes about 300 lines).
3. Documents, as in 5.2b: `driver-sound.md`, `driver-network.md`, `driver-wifi.md`, `driver-bluetooth.md`, `driver-rtc.md`, `driver-nvram.md`, `driver-i2c.md` in `doc/internals/drivers/`, a section for every function, with links. Examples: a TCP connection from `network_connect` to `network_close` with the events and `ERROR_NETWORK_TRY_LATER`, joining a Wi-Fi network, pairing a keyboard. Also the Code map in `.claude/modules/kernel/drivers.md`.

`make test` and `make test-threads` must pass.

## Open

In OPEN_QUESTIONS: "IPv6".
