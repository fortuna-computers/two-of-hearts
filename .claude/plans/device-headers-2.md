# Device types: sound, network, Wi-Fi, Bluetooth, clock, small storage, I2C (5.2c)

**Goal:** the other headers in `kernel/devices/`. After 5.2b, which sets the pattern: read its headers and `test/kernel/devices.c` first. Used from 6.6 on.

## Decisions

What each call does and why: `design.md` "Sound", "Network", "Wi-Fi control and Bluetooth control", "Clock, small storage and I2C bus", and the decisions named there. (i): may come from an interrupt. The other events come from threads.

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

```c
typedef struct { bool v6; uint8_t bytes[16]; /* 4 used in IPv4 */ uint16_t port; } NetAddress;
typedef struct Connection Connection;   /* the driver's; TCP connection, TCP server or UDP */
typedef struct { char name[16]; bool connected, automatic; NetAddress address, gateway, names; uint8_t prefix; } NetInterface;
```

`owner` is the module's pointer, given back in each event. No call waits. After `close` returns, no event comes for that owner.

| Driver | |
|---|---|
| `find_address(d, const char *name, void *owner)`, `find_name(d, const NetAddress *, void *owner)` | Ends with an event |
| `cancel_find(d, void *owner)` | No event comes after it |
| `connect(d, const NetAddress *, void *owner, Connection **)` | |
| `serve(d, uint16_t port, void *owner, Connection **)` | `ERROR_NETWORK_PORT_IN_USE` |
| `accept(d, Connection *server, void *owner, Connection **, NetAddress *from)` | After `NET_VISITOR`. `ERROR_NETWORK_NOTHING_NOW` if there is none |
| `open_udp(d, uint16_t port, void *owner, Connection **)` | 0: any free port |
| `send(d, c, const void *, size_t, size_t *sent)`, `receive(d, c, void *, size_t, size_t *got)` | As much as fits or is there; `ERROR_NETWORK_NOTHING_NOW` if nothing; `receive` gives OK with 0 bytes when the other side ended |
| `send_to(d, c, const NetAddress *, const void *, size_t)`, `receive_from(d, c, NetAddress *, void *, size_t, size_t *)` | UDP, whole messages |
| `end_sending(d, c)`, `close(d, c)` | |
| `set_option(d, c, NetOption, int)`, `get_option(d, c, NetOption, int *)` | `NET_KEEPALIVE` for now |
| `interfaces(d, NetInterface *list, unsigned size, unsigned *count)`, `set_interface(d, const NetInterface *)` | By name |

Events: `found_event(owner, Error, const NetAddress *list, unsigned count, const char *name)`, `changed_event(owner, NetEvent, Error)` with `NET_CONNECTED`, `NET_VISITOR`, `NET_DATA`, `NET_ROOM`, `NET_FAILED`, and `interfaces_changed_event(d)`. The first two take the `Device` too, as first argument.

Errors: `ERROR_NETWORK_NOTHING_NOW`, `ERROR_NETWORK_PORT_IN_USE`, `ERROR_NETWORK_REFUSED`, `ERROR_NETWORK_NOT_FOUND`, `ERROR_NETWORK_UNREACHABLE`, `ERROR_NETWORK_CONNECTION_LOST`.

## `wifi.h`

- `WifiNetwork`: `name[33]`, `int signal` (dBm), `bool needs_password`.
- Driver: `set_on(d, bool)`, `set_country(d, const char *code)`, `search(d, bool)`, `join(d, const char *name, const char *password)` (NULL without one), `leave(d)`. `ERROR_WIFI_RESTART_NEEDED` from `set_country`: the module then calls `driver_restart`.
- Events: `nearby_event(d, const WifiNetwork *)`, `joined_event(d, Error)` (OK, `ERROR_WIFI_WRONG_PASSWORD`, `ERROR_WIFI_NOT_IN_RANGE`), `dropped_event(d)`.

## `bluetooth.h`

- `BluetoothAddress`: `bytes[6]`, `bool random`. `BluetoothDevice`: address, `name[48]`, `DeviceType type`. `PairedDevice`: a `BluetoothDevice` and `keys[256]` with `keys_size`, bytes that only the driver understands.
- Driver: `set_on(d, bool)`, `search(d, bool)`, `pair(d, const BluetoothAddress *)`, `accept(d, const PairedDevice *list, unsigned count)` (replaces the previous list), `disconnect(d, const BluetoothAddress *)`.
- Events: `nearby_event(d, const BluetoothDevice *)`, `type_number_event(d, const BluetoothAddress *, uint32_t)` (6 digits, zeros in front), `paired_event(d, Error, const PairedDevice *)`.
- Before writing it, check in IDF's NimBLE (`ble_store.h`) that the keys of one device fit 256 bytes, and correct the number if not.

## `clock.h`, `storage.h`, `i2c.h`

- `ClockDriver`: `read(d, int64_t *utc_us, bool *trusted)`, `set(d, int64_t utc_us)`; microseconds since 1970.
- `StorageDriver`: `get(d, const char *name, void *, size_t size, size_t *got)`, `set(d, name, const void *, size_t)`, `remove(d, name)`. `STORAGE_VALUE_MAX` 4096, `STORAGE_NAME_MAX` 15 (the limit of NVS, IDF's store, without its final zero). `ERROR_STORAGE_NO_VALUE`, `ERROR_STORAGE_FULL`.
- `I2cDriver`: `exchange(d, uint8_t address, const void *out, size_t out_size, void *in, size_t in_size)`; a size of 0 leaves that half out. An address where nobody answers is `ERROR_I2C_NOBODY`, not `ERROR_NO_ANSWER`: the bus works, so it isn't restarted.
- `clock.h` must not hide the C library's names: call the file `clock_device.h` if an include finds the wrong one.

## Steps

1. The seven headers. Their errors go in the list in `kernel/driver.h`, each with its text in `error_text`.
2. `test/kernel/devices.c` gets the seven types (split it if it passes about 300 lines).
3. Documents: `doc/internals/device-types.md`, and the Code map in `.claude/modules/kernel/drivers.md`.

`make test` and `make test-threads` must pass.

## Open

In OPEN_QUESTIONS: "IPv6".
