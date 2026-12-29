# The start without a keyboard (7.16c)

Goal: a computer that starts without a keyboard searches for a Bluetooth one, and says what to do in `/dev/bluetooth/first_keyboard` and in the log. After 7.16b. In the emulator.

Decisions: `modules/kernel/bluetooth.md`.

## Is there a keyboard?

New in `kernel/driver.h`: `bool device_exists(const char *type)`, true if a working driver has a device of this type, whoever has borrowed it. Why: while kshell is open the module `input` has no keyboards. From threads only; it takes the lock that covers the devices.

## How (`kernel/bluetooth/first-keyboard.h`, `.c`)

A small state machine, run by the module's thread every 500 ms while it isn't over. Its function takes the time and what is there as arguments, so that tests don't wait.

| `state` | When | Message |
|---|---|---|
| `wait` | from the device's coming, 3 s | none |
| `wake` | no keyboard after 3 s, and one is paired: until 10 s | `No keyboard. Press a key on NAME.` |
| `search` | after that | `No keyboard. Put a Bluetooth keyboard in pairing mode and hold it close to the computer.` With one paired, also `Or press a key on NAME.` |
| `number` | the new one must type | `Type 042317 on NAME, then Enter.` |
| `done` | a keyboard is there, or the radio is off | none; `Keyboard connected.` if a message had been shown |

- With several keyboards paired: `on a paired keyboard` in place of NAME.
- The search is that of 7.16b, wanted by this too.
- **Which one**: every 2 s, the strongest in `nearby` with `kind` keyboard, heard for at least 1 s. Paired by `pairing_start(..., for_start)`.
- One that failed with `ERROR_BLUETOOTH_NO_NUMBER` is tried again only when it is close; one that failed otherwise, after 30 s. So a neighbor's keyboard doesn't keep the others from their turn.
- With 8 paired: the oldest that isn't connected is forgotten, once the new one has paired.
- A pairing that a program asked for goes first; this one waits.
- It ends as soon as `device_exists("keyboard")`, also in the middle of a pairing, which is then given up, unless the keyboard is the one being paired.
- `done` is for good: a keyboard lost later doesn't begin it again.

`/dev/bluetooth/first_keyboard` is a database with `state`, `number` (only in `number`) and `name` (of the one that types or is to be woken, if there is one). Setting `state` to `search` begins again from there if it is `done`, there is no keyboard and the radio is on; otherwise `ERROR_BAD_REQUEST`. Any other change is `ERROR_NOT_SUPPORTED`. Each new message goes to the log, once.

`kernel/bluetooth.h` has only `void bluetooth_first_message(const char *state, const char *name, const char *number, bool paired_too, char *text, size_t size)`, which makes the texts of the table, for the log and for kshell (7.16d). So the database also has `paired`, true if one of the paired could be woken.

The emulator always has the PC's keyboard. A new option, `--no-keyboard`, leaves it out. With it, `make run` shows the whole thing with the invented peers: `Test simple keyboard` (-30) is the strongest, and pairs without a number.

## Tests

`test/kernel/bluetooth-first.c`, both platforms, with fake drivers:
- A keyboard there from the start, one after 2 s: no message. None paired: `search` at 3 s. One paired: `wake`, `search` at 10 s. It wakes up in each state. A USB one in each state, also in the middle of a pairing.
- The strongest of three; a far one without the number, then held close; a wrong number, and again after 30 s; mice and others are ignored.
- 8 paired: the oldest away one goes, only after success; if all 8 are connected (none of them a keyboard), a line in the log, and it stays in `search`.
- Radio off at the start, and turned off in the middle. Lost after `done`: nothing. `state = "search"` in each state.
- The keyboards borrowed, as by kshell: still there.

`test/pc/bluetooth.c`: `--no-keyboard`, the messages in the log in order, and the end.

`make test-all`, `make test-threads`.

## Documents

`doc/internals/bluetooth.md`; `drivers.md`: `device_exists`; `emulator.md`: the option. New `doc/user/bluetooth.md`: what to do without a keyboard. The Code map.
