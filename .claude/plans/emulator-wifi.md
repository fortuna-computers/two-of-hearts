# The emulator's invented Wi-Fi (6.6d1)

**Goal:** the driver `wifi`, with three invented networks; joining one connects the network driver's `wifi` interface.

**Decisions:** `modules/kernel/drivers.md` "The emulator's other devices (6.6)". `wifi.h` doesn't change. After 6.6c2, for `network_set_connected`.

Read first: `doc/internals/drivers.md` "Writing a driver" and "wifi.h"; `platform/pc/screen.c` for a driver with a thread.

## The driver: `platform/pc/wifi.c`

In `pc.h`: `extern WifiDriver wifi_driver;` (device `PC Wi-Fi`), `void wifi_init(void);` and, as a fault, `void wifi_drop(void);` (harmless when nothing is joined).

The networks, in a table:

| Name | Signal | Joining |
|---|---|---|
| `Hearts` | -45 | password `twoofhearts`; another, or none, is `ERROR_WIFI_WRONG_PASSWORD` |
| `Cafe` | -65 | no password; one that is given is ignored |
| `Neighbor` | -85 | needs a password, and every one is wrong |

Any other name: `ERROR_WIFI_NOT_IN_RANGE`.

- One thread, which sleeps until the next thing is due: a search's next network, a search's end, the end of joining. One lock, also held during the events (a module never holds a lock of its own during a call).
- **Search**: one network each 100 ms, in the table's order, and all again every second, with the signal up to 3 dB away (`random_bytes`). The end after `seconds`. Searching while joined or joining works.
- **Join**: leaves the present network at once, without a dropped event; the result comes after 500 ms. A second `join` replaces one in progress: only one `joined_event`, the new one's. With `OK`: the `joined_event`, then `network_set_connected(NETWORK_WIFI, true)`.
- **Leave**, **off** and `stop`: `network_set_connected(NETWORK_WIFI, false)`, no dropped event. `leave` with nothing joined is OK.
- `wifi_drop`: the interface first, then `dropped_event`.
- `signal`: as in a search. While only joining: `ERROR_BAD_REQUEST`.
- Off: all but `set_on` and `set_country` are `ERROR_BAD_REQUEST`. `set_on` with the present state is OK and changes nothing. A name of 0 or more than 32 characters: `ERROR_BAD_REQUEST`. The country: two capital letters, only while off; nothing else depends on it.
- After a driver restart: off, no country.
- A log line for each network joined, left and dropped, never with the password.
- Locks: `wifi.c`'s before the network's (`network_set_connected`), never the other way.

## Steps

1. `wifi.c`, `pc.h`, `drivers.c` (after `network`), `main.c`, `Makefile`.
2. Tests; `make test`, `make test-threads`.
3. Documents, same commit: `doc/internals/emulator.md`, a section "Wi-Fi" with the table; Code map.

## Tests

`test/pc/wifi.c`, with modules of its own for Wi-Fi and network:
- Off: each call's error. Country: good, `br`, `BRA`, and while on.
- A search of 1 s: the three networks, right fields, one end, not before 1 s. A second one while it runs; 0 seconds. `stop_search`: nothing more comes.
- Each row of the table, with the right and the wrong password, NULL, and an unknown name.
- Joined: the network's `wifi` interface is connected, after the `joined_event`; `leave`, off and `wifi_drop` disconnect it, and only the last gives `dropped_event`, once.
- Join another while joined; join twice at once: one event. `leave` while joining: none.
- Off during a search and a join: no event.
- `driver_restart` while joined: off, the interface disconnected, and all works again.

## Open

Nothing.
