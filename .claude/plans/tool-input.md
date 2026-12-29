# The PC tool: `type`, `key`, `mouse` (3.6c3)

Goal: the PC types and uses the mouse as a user. After 3.5c3 and 7.12c.

Decisions: as in 3.6c1; the messages: `modules/kernel/input.md` and `doc/internals/input.md`.

## In the package (`scripts/pc_link/input.py`)

```python
computer.type("Olá!\n")
computer.press("c+C")               # also "a+F4", "EN", "DN": the codes of input.md
computer.hold("LS"); computer.release("LS")
computer.move_mouse(412, 230); computer.click(412, 230, button="l"); computer.wheel(-3)
computer.drag((10, 10), (200, 50))
```

- **The present `type`, which sends keys to kshell on the cable, becomes `type_in_kshell`**, in `Computer`, `Link`, `terminal.py`, `board_tests.py`, the tests and the page: one name, one thing.
- `/dev/keyboard/events` and `/dev/mouse/events` are opened to write at the first use, and stay open until `close`: the close releases what is held (7.12b).
- `type`: for each character `K+ c`, `K- c`. K is its capital (`A`) for `a` to `z` and U+00E0 to U+00FE but U+00F7, the character itself for the rest. `\n` is `EN`, `\t` `TB`, a space `SP`. An uppercase letter goes between `LS+s` and `LS-`, with `s` in its press and release. A symbol goes without Shift, since the PC doesn't know the layout: say it in `doc/`, with `press` for who needs the real keys.
- `press("c+C")`: letters `s`, `c`, `a`, `w` before the `+`, any number of them (`cs+T`); presses `LC`, `LS`, `LA`, `LW`, then the key, then releases in the reverse order. A single letter without Ctrl, Alt or Windows also gives its character. The key `+` alone is `+`, and `c++` works.
- `click` moves first, when it has a position. Buttons `l`, `m`, `r`. A double click is two clicks without a pause.
- Unknown names: the kernel's `ERROR_BAD_REQUEST`, with the message in the text.
- Nobody reading: events are dropped, by design. `computer.wait_keyboard_reader(seconds)` and `wait_mouse_reader` wait for the values `input.keyboard_in_use` and `mouse_in_use`: look again each 50 ms.

## Commands

```sh
scripts/pc-link.py type "hello"         # only that, without Enter
scripts/pc-link.py key c+C DN DN EN     # one after the other
scripts/pc-link.py mouse 412 230 click
scripts/pc-link.py mouse 10 10 down 200 50 up
scripts/pc-link.py mouse 400 300 wheel -3
```

`type` sends exactly the text, and `\n` in it isn't translated: Enter is `key EN`. The words of `mouse` are done in order: two numbers, `click`, `double`, `right`, `middle`, `down`, `up`, `wheel N`. If nobody reads, the command says so in the standard error and ends with 1.

## Tests

`test/pc/pc-link.py` with a stream open to read in the same script (the PC can read `/dev/keyboard/events` too): each call gives exactly the messages expected; `é`, `ç`, `!`, `+`; held keys released by `close`; nobody reads. `pc-link-tool.sh`: each command once, and wrong words. `--nano`: `type` and `click`.

## Documents

`doc/user/pc-link.md`: "Keyboard and mouse"; `doc/internals/pc-tool.md`; `doc/internals/input.md`: an example from the PC. Code map.
