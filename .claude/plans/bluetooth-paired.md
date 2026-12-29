# `/dev/bluetooth`: the paired ones and the settings (7.16a)

Goal: the module `bluetooth` turns the radio on, remembers what is paired in the NVRAM, and shows it in `paired` and `settings`. Adding an entry is 7.16b. After 7.10b and 7.10c. All in the emulator; the Nano only compiles it.

Decisions: `modules/kernel/bluetooth.md`. Read `doc/internals/drivers.md` "bluetooth.h", `doc/internals/resolver.md` "OpenCall", `platform/pc/bt.c`.

## The driver's new event (`kernel/devices/bluetooth.h`)

```c
/* A peer of the list connected or disconnected. Its address is the permanent one. For one that is
 * being paired, it may come before the paired event. */
static inline void bluetooth_connected_event(Device *d, const BluetoothAddress *a, bool connected);
```

- `BluetoothEvents` gets `connected_event`. The emulator sends it in `set_connected` (`platform/pc/bt.c`), also when the radio goes off, not during `stop`.
- If 5.8d is done, the Nano sends it from `bt-paired.c`; otherwise its plan has it.

## The NVRAM (`kernel/stored.h`, `stored.c`)

7.10b builds it (its plan). Here only used: `stored_get`, `stored_set`.

## The module (`kernel/bluetooth/`)

- `bluetooth.c`: `MODULE(bluetooth_init)`, the part `bluetooth`, `BluetoothEvents`, the thread, the settings.
- `paired.h`, `paired.c`: the list, its bytes in the NVRAM, the resource `paired`.
- `internal.h`: what these share, the lock and the state.

**One thread**, `bluetooth`, makes every call to the driver, between `device_begin` and `device_end`, with no lock of the module held. The events and the resources only change the state under the lock and wake it. The emulator sends events with its own lock held, so an event never calls the driver.

- `resolver_add("bluetooth", ...)` when the first device comes, and `resolver_remove` when it goes, in the thread. A second device is ignored, with a line in the log.
- After `added_event`, which also comes after each restart of the driver, and once the settings were read (`settings_register`): `set_paired` with the whole list, then `set_on`.
- A call that fails: `driver_retry`, as `drivers.md` says.

**The list**: at most 8, in the order in which they were paired. Each has the address that is its key, and the `BluetoothPairing`.

**In the NVRAM**, the value `bt-paired`: a byte 1 (this format), a byte with how many, then for each the key's address and the fields of `BluetoothPairing` one by one, with only `keys_size` bytes of keys. A `_Static_assert` checks that 8 of the largest fit in `NVRAM_VALUE_MAX`.
- Read once, before the first `set_paired`. `ERROR_NVRAM_NO_VALUE`: none paired. Another format or a broken length: none, a line in the log, and the next save replaces it. Any other error: none, a line in the log, and each save first tries to read again and fails with that error, so that the old list isn't lost.
- Written in the thread, only when the bytes differ. A failure goes to the log, and the list stays right until the restart.

## Resources

`/dev/bluetooth` is a folder with `nearby` (7.16b), `paired`, `settings` and `first_keyboard` (7.16c); each appears with its task.

**`paired`**, a database: keys are addresses in capitals with `:`, small letters are accepted. In each:

| Key | |
|---|---|
| `name` | text, empty if it never told |
| `kind` | `keyboard`, `mouse` or `other` |
| `state` | `connected` or `away`; 7.16b adds `pairing` and `failed` |

`update`: `DB_REMOVE` of an address forgets it: out of the list, saved, `set_paired` without it. Several in one update are fine. Unknown: `ERROR_NOT_FOUND`. All else is `ERROR_NOT_SUPPORTED` until 7.16b. `resolver_changed` for the entry when its state changes.

**`settings`**: `on` and `pair_without_number`, both true or false, in `/settings/system` as `bluetooth/on` and `bluetooth/pair_without_number`. As `input-settings.md` does for the keyboard: checks all first, takes effect at once, `settings_save_bool`. `rom/settings/system` gets `[bluetooth]` with `on = true` and `pair_without_number = false`, and a comment for each.

## The part

Values: `on`, `pair_without_number` (both can be changed, through the same function as the settings), `radio` (`none`, `off`, `on`), the list `paired` (name, address, kind, connected). Not `state`: every part has one already. Never a key. Actions: none.

## Tests

`test/kernel/bluetooth-paired.c`, `fresh`, both platforms, with a fake driver as in `devices-network.c` and a fake NVRAM as in `devices-other.c`:
- An empty NVRAM; two saved ones read and given to the driver, before `set_on`; forgetting one, also the one connected, and two at once; the NVRAM isn't written when nothing changed.
- A wrong format, a length that is cut, a count of 9, an NVRAM that fails to read (nothing overwritten) and to write, no NVRAM.
- `on` false at the start: the radio never goes on; changed while running; saved. Each refusal with nothing changed.
- `connected_event`: the state, and a subscriber hears it; for an unknown address nothing happens.
- A restart of the driver: list and radio again. A device that goes away while `paired` is open: `ERROR_GONE`.
- Threads: events, a reader and changes of `on`, 1,000 rounds, also in `make test-threads`.

`test/pc/bt.c`: the new event. Check the tests that register the types `bluetooth` or `nvram` themselves and start the whole kernel (`test/nvram-common.h`, `test/kernel/devices-other.c`, `test/nano/bt*.c`): two modules for one type are a kernel crash.

`make test-all`, `make test-small`.

## Documents

New `doc/internals/bluetooth.md` (paths, keys, errors, NVRAM). `drivers.md`: the event. `doc/user/settings.md`: the two settings. `resolver.md`: the table of what is registered. `emulator.md`. The Code map in `modules/kernel/bluetooth.md`. `internals.svg` if the paths there change.
