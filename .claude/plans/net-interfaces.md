# `/net/interfaces` and `/net/settings` (7.15f)

Goal: the addresses of the computer, a fixed one for Ethernet, and the computer's name, told to the router. After 7.15b and 7.10c.

Decisions: `modules/kernel/net.md` "The computer tells the router its name", "A fixed address belongs to each Wi-Fi network", "The plan of `net`".

## The driver's new call (`kernel/devices/network.h`)

```c
/* The computer's name, told to the router the next time that an interface asks for an address.
 * 1 to 63 letters, digits and hyphens, without a hyphen at either end: otherwise ERROR_BAD_REQUEST. */
static inline Error network_set_name(Device *d, const char *name);
```

`set_name` in `NetworkDriver`. The emulator only remembers it and shows it as the value `name`. The Nano leaves it NULL until 7.15j: `ERROR_NOT_SUPPORTED` isn't logged as a fault.

## Paths

**`/net/interfaces/ethernet`** and **`wifi`**, databases:

| Key | |
|---|---|
| `connected` | true or false |
| `automatic` | true: the router gives the addresses |
| `address`, `gateway`, `name_server` | texts, empty when there is none |
| `prefix` | 24 is 255.255.255.0 |

- The names come from `network_interfaces`, so one that the driver doesn't have isn't there.
- `ethernet` can be changed: `automatic` false needs `address` and `prefix` (1 to 30), in the same flush or from before; `gateway` and `name_server` can be empty. IPv4 only. All checked first, then `network_set_interface`. Setting an address while `automatic` is true: `ERROR_BAD_REQUEST`.
- `wifi` is only read: its fixed address is in the network's entry (7.15g2).
- `interfaces_changed_event` wakes the thread, which reads the list again and calls `resolver_changed` for what changed.

**`/net/settings`**: `name`, `set_clock`, `clock_server`. The last two are used by 7.15h: here only kept, with their checks (a host, with an optional port).

## Saved

In `/settings/system`, with `kernel/settings.h`: `net/name`, `net/set_clock`, `net/clock_server`, and `net/ethernet_address`, `net/ethernet_prefix`, `net/ethernet_gateway`, `net/ethernet_name_server`. An empty `ethernet_address` means automatic. `rom/settings/system` gets `[net]` with the defaults (`two-of-hearts`, true, `pool.ntp.org`, and the empty ones) and a comment for each.

In `ready`, and after each `added_event` of the driver once `ready` came: the name first, then Ethernet's address, in the thread. A wrong value in the file: a line in the log, and the default.

The part gets the values `name`, `set_clock`, `clock_server` (through the same functions) and the list `interfaces`.

## Tests

`test/kernel/net-interfaces.c`, `fresh`, both, with the fake driver and a card: each key; each refusal, with nothing changed; fixed, back to automatic; saved, and given again after a restart of the driver, name first; an interface that disconnects, with a subscriber; names of 63 and 64 bytes, with `_`, with a hyphen at the end; a bad file.

`test/kernel/devices-network.c` and `test/pc/network-names.c`: the new call. `test/pc/restart.c`: a name changed is still there.

`make test-all`.

## Documents

`drivers.md`: `network_set_name`. `doc/internals/net.md`. `doc/user/settings.md`: the name, a fixed address. `emulator.md`. Code map.
