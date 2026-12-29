# `/net/wifi`: searching and joining (7.15g1)

Goal: `nearby` finds, adding to `known` joins, and a lost network comes back. Known networks live in memory: saving them is 7.15g2. In the emulator. After 7.15f.

Decisions: `modules/kernel/net.md` "A Wi-Fi network is saved only after joining it works", "The small choices of `net`", "The plan of `net`". The driver: `doc/internals/drivers.md` "wifi.h", `kernel/devices/wifi.h`.

## Files (`kernel/net/`)

`wifi.h`, `wifi.c`: `WifiEvents`, the thread `wifi` and its states. `wifi-nearby.c`, `wifi-known.c`: the two databases. **A thread of its own**, because from 7.15g2 it saves on the card, and connections mustn't wait for that. It makes every call to the driver, with no lock of the module held; events and resources change the state and wake it.

`/net/wifi` is there only while there is a Wi-Fi device; otherwise `ERROR_FILE_NOT_FOUND`.

## `settings`

`on` and `country` (two capital letters, or empty: not set), saved as `net/wifi_on` and `net/wifi_country`; defaults true and empty. A new country with the radio on: off, set, on again, and it joins again. After `added_event` and `ready`: country, then on.

## `nearby`

- One `Resource`: its first open begins the search and its `close` ends it, as in `bluetooth-pairing.md`. `wifi_search(d, 30)`, again at each `search_ended_event`. Read-only. Empty with the radio off.
- By name: `signal` (dBm), `needs_password`. Gone after 60 s without being heard. At most 64; the one silent for longest gives its place.

## `known`

Adding: `home` = {}, `home/password` = `"..."` (missing: an open network), then the flush.

| Key | |
|---|---|
| `password` | only to set: reading it is `ERROR_NOT_FOUND`, and it isn't listed |
| `state` | `joining`, `connected`, `away`, `failed` |
| `error` | only when failed |
| `saved` | false until 7.15g2 |
| `signal` | only when connected; asked with `wifi_signal` in `get` |

| The update | Answer |
|---|---|
| A name over 32 bytes or empty, a password over 63, another key or type, more than one new network | `ERROR_BAD_REQUEST` |
| Another first join is running | `ERROR_IN_USE` |
| The radio is off | `ERROR_BAD_REQUEST` |
| 32 are known | `ERROR_NO_MEMORY` |
| Moving | `ERROR_NOT_SUPPORTED` |

A new `password` for one that exists is a first join again, with the old password kept until the new one works.

## The thread

- **First join**: `wifi_join`, leaving the present network. Wrong password: up to 3 tries, then `failed`. Not in range: `failed` at once. `OK`: `connected`. After a failure it goes back to the network it was on. A failed one that never worked stays, shown, until it is removed or another 8 failed: then the oldest goes. It is never joined by itself.
- **Choosing**, at the start, after a drop, after the present one is removed: search for 4 s, then join the strongest known one; if it fails, the next. If the search found none of them, try the last one used directly, since a hidden network isn't found. None: wait 1, 2, 4... up to 60 s, and search again, for ever. A success starts the waits from 1 s again. If `nearby` is open, its search serves both.
- A network that worked before is never `failed`: any error means `away`.
- Connected, it doesn't look for a stronger one.
- Removing: a first join in progress is given up with `wifi_leave`; the present one is left, and another chosen.
- Radio off: all `away`. The driver restarted: country, on, choose.
- `joined_event` within 30 s is the driver's promise; after 35 s without it, `wifi_leave`, a line in the log, and it counts as not in range.
- Automatic addresses: `network_set_interface("wifi")` with `automatic` before each join. (7.15g2 gives the fixed one.)

The log tells each network joined, lost and refused. **Never a password**, in the log, in the part or in an error. The passwords are in memory of the module, cleared when freed.

The part: values `wifi_on`, `wifi_country`, `wifi_network`, `wifi_state`; the lists `wifi_nearby` and `wifi_known` (name, state, saved).

## Tests

`test/kernel/net-wifi.c`, `fresh`, both, with fake `wifi` and `network` drivers, and the time given by the test: each row of the table; wrong twice, then right; wrong three times, and back to the old one; not in range; replaced password, good and bad; two known, the strongest chosen, then the other when it fails; a drop and the waits 1, 2, 4... 60, 60; hidden; removed in each state; the radio off in each state; a new country; `nearby` opened twice, closed, during a choice; 65 found; the driver restarted in each state; no answer for 35 s; the password in no text, value, listing or line of the log (search all of it).

`test/pc/net-wifi.c`, the whole kernel with the emulator's networks (`doc/internals/emulator.md` "Wi-Fi"), `wifi_drop`, and a connection over it.

`make test-all`, `make test-threads`.

## Documents

`doc/internals/net.md`: Wi-Fi, with an example that joins. `doc/user/settings.md`: `on`, `country`. Code map.
