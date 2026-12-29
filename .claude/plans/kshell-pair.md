# Kshell: `pair`, and opening without a keyboard (7.16d)

Goal: Bluetooth devices are paired in kshell, also the first keyboard, on the computer's own screen. After 7.16c and 4.3b (`kshell_then`, `kshell_work`).

Decisions: `modules/kernel/bluetooth.md` "Kshell pairs too", "The small choices of `bluetooth`". Read `doc/internals/kernel-kshell.md` "A command that needs keys".

`kshell/commands-bluetooth.c`, with a table of its own in `kshell_commands`. It uses only `/dev/bluetooth`, with the `db_` calls, as a program would: nothing of the module by name. The databases are opened and closed with `kshell_work`, since only the other thread may get stuck; while waiting, they are read every 200 ms in it too. Not after a crash. (`kernel/bluetooth.h` below has only the texts.)

## The command

- **`pair`**, for a person:
```
> pair
Searching. Put the new device in pairing mode. Esc leaves.
1  Bluetooth Keyboard   keyboard  -52 dBm  close
2  MX Anywhere          mouse     -70 dBm
Which one? 1
Type 042317 on the new device, then Enter.
Bluetooth Keyboard is connected.
```
  - The list is written again below the line when it changes, at most once a second. A device keeps its number until the command ends, also if it goes away and comes back; choosing one that is gone says so. Up to 20; without a name, the address shows.
  - Only keyboards and mice, unless nothing else is there.
  - The number is typed with Enter, up to 2 digits. Esc or Ctrl-C leaves at any time; during a pairing it removes the entry, which gives it up.
  - A failure prints the entry's `error`, and the search goes on. The failed entry is removed.
  - The radio is off: `Bluetooth is off: set bluetooth.on yes`. No `/dev/bluetooth`: `there is no Bluetooth`.
- **`pair list`**: name, address, kind, state. Also from a script.
- **`pair forget NAME`**: a name or an address. Two with that name: it asks for the address, and forgets none. Also from a script. Tab completes both.
- `pair` alone from a script: `pair needs somebody at the keys`.

## Opening without a keyboard

In `kshell_run`, between the title with `check` and the first prompt, only when kshell wasn't opened by a script or after a crash:

- If `device_exists("keyboard")`, nothing changes.
- Otherwise, if `first_keyboard` is `done`, set its `state` to `search`. Refused (radio off) or no `/dev/bluetooth`: the prompt, as always.
- It shows the message of its state, those of `bluetooth-first-keyboard.md`, and each new one in the next line. The texts are in one function of the module's header, `kernel/bluetooth.h`, so that the log and kshell say the same.
- When the keyboard is there: `Keyboard connected.`, and the prompt.
- Any key, which can only come from the cable, gives the prompt at once and is kept as the first of the line. `KEY_SCRIPT` too. `KEY_NEW_SCREEN` shows all again.
- BOOT pressed again meanwhile does what it does today.

## Tests

- `test/pc/kshell-pair.c`, with the emulator's peers: the keyboard with its number, the mouse, the speaker that refuses, the simple keyboard; `bt_fail_next_pairing`, then again; Esc in the list and during a pairing; a number that isn't in the list; the radio off; `pair list`, `pair forget` by name and address, unknown.
- `test/pc/kshell-screen.c`, with `--no-keyboard`: opened as with BOOT, the messages, then the prompt, and `input_paired_key` types in it (nothing types on the simple keyboard, which is the strongest: `bt_fail_next_pairing` first, so that the search takes `Test keyboard` next). A key from the cable in the middle. With the search `done` before.
- `test/pc/kshell-script.c`: the three forms.

`make test-all`. Send Andre a screenshot of the opening without a keyboard.

## Documents

`doc/user/kshell.md`: `pair`, and opening without a keyboard. `doc/user/bluetooth.md`: pairing, forgetting, holding it close. The Code map of `kshell.md`. `design.md` "Kshell": the command in its list. `STATUS.md`: `bluetooth` is done but for the Nano and the screen.
