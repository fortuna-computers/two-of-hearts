# Kshell uses the chosen layout (7.12e)

Goal: kshell types with the layout chosen in `input`, dead keys included, instead of its own US table. After 7.12b.

Decisions: `modules/kernel/input.md`.

## How

- In `kshell/keyboard.c` the table `layout` goes. `translate` uses `key_name` and `key_character` (`kernel/input/key.h`), with the layout of `input_layout()`, asked once for each key.
  - A fixed code (`EN`, `UP`, `K5` without a character...) gives the `KshellKey` of the same meaning, by a small table of names; `KE` is Enter.
  - Ctrl and a letter: by the key's name, so by what is printed on the key.
  - Otherwise the character. One that the font can't show is typed all the same, as from the cable.
- `KeyboardParser` gets the layout, a `DeadKey` and Num Lock, which kshell now also follows: on when it opens, with its light. Update the decision "The light of Num Lock is on while kshell is open" in `modules/kernel/kshell.md`.
- **It still works when `input` is stuck or the kernel crashed**: it uses only constant tables and one atomic pointer, no lock and no thread of `input`. After a crash kshell has no keyboard anyway (DECISIONS "Crash calls in three kinds of drivers").
- Kshell keeps its own repeats, times and locks: it borrows the devices, and `input` sees them go away.

## Tests

`test/kshell/keyboard.c`: what it has stays, with one change: key 100 on US is now `<` and `>`, as in the card's table. New: ABNT2 with `ç` and `/`; US International with `á` and `'` alone; Ctrl+A on the French layout; a change of layout with a dead key waiting; the pad with Num Lock off.

`test/pc/kshell-screen.c`: `set input.layout us-intl`, then `á` in the line.

`make test-all`.

## Documents

`doc/user/kshell.md`: the layout, no longer US only. `doc/internals/kernel-kshell.md`. The Code map of `kshell.md`. DECISIONS "US layout only, until `input` (7.12)": say that it is done.
