# The PC tool runs kshell commands (3.6b2)

Goal: `scripts/pc-link.py kshell "show fs" "tasks"` prints the answers of kshell, in the emulator and with `--nano`, also after a crash; `computer.kshell("show fs")` does it in Python. After 3.6b1, whose answers it reads (`doc/internals/kernel-kshell.md` "Commands from a script").

Decisions: `modules/kernel/kshell.md` "Commands from a script (3.6b)".

## In Python

- **`computer.kshell(command, seconds=30)`** returns the answer, a `str` without its frame. It opens kshell if needed, and leaves it open. `computer.close_kshell()` closes it only if `kshell` of this object opened it and the kernel hasn't crashed.
- **Finding it, before the first command.** Send `\x01\r`. If the empty answer (the lines `\x02` and `\x03`) comes in 0.5 s, kshell was already open. Otherwise send `\x1c`, and `\x01\r` again every 0.5 s until an answer, at most 10 s: opening may wait 5 s for something stuck. Then a `TimeLimit` that says so. (While kshell is closed, `pc-link` ignores `\x01\r`: `take_text` in `pc-link.c` looks only for Ctrl-\. On a crashed Nano the first byte opens kshell: `run_kshell` in `platform/nano/system.c`.)
- **A command**: send `\x01` + command + `\r`, then wait for the line that is exactly `\x02` + command, and take the lines up to the one that is exactly `\x03`. Late empty answers don't match, so they do no harm. Before sending: at most 255 bytes, no control characters, or `ValueError`.
- **Marks inside an answer.** The answer of `log` can have `kernel: CRASH: ` and `kernel: Two of Hearts `, which `_add_line` in `link.py` takes for a crash or a restart. Between `\x02...` and `\x03` they don't count, nor does the title of a crashed kshell. A real crash can't be in there, since kshell sends an answer in one go.
- **After a crash** every wait of `link.py` raises `Crashed`, but `type` still works. `kshell` must work too: if the kernel had already crashed when it was called, only the end of the line ends it. If the kernel crashes during the call, it raises `Crashed`.
- For a board that had crashed before `join`, no request is made, so nothing else needs to change: the title in the text ("The kernel crashed: ") tells that `close_kshell` must do nothing.
- **`restart`** never answers. When the computer closes the link, or on a cable its first line comes, `kshell("restart")` returns an empty text, and the object is over, as after `run("pc-link", "restart")`. On the cable `START_MARK` ends the link only in the state PAUSED today; here no connection was opened.

## The command

`kshell COMMAND...`, each argument one command, in the order given. After each, its answer on the standard output, as it is. With more than one, a line `kshell> COMMAND` comes before each answer.

- At the end, also after an error or Ctrl-C, it calls `close_kshell`. If kshell was already open it stays open.
- An explicit `exit` or `restart` must be the last one: otherwise a `Failure` before anything is sent.
- Status 0: all of them ran, whatever kshell answered. Status 1: the kernel crashed (with its report and the names, as the other commands), or no answer in 30 s. Then it says that kshell may be waiting for an answer, and how to look: `make nano-kshell`, or the emulator's terminal.
- Without commands it is the interactive kshell of 3.7a2. If that is done, `COMMAND` becomes optional here; if not, at least one is needed, and 3.7a2 makes it optional.

## Steps

1. `link.py`: the frame, and waiting after a crash. `computer.py`: `kshell`, `close_kshell`.
2. `pc-link.py`: the command.
3. The Nano: `make nano-flash`, then by hand `--nano kshell "show" "heap"`, and after a crash made on purpose, if the build on the board has a way to make one.
4. Documents and the Code map of `modules/kernel/pc-link.md`.

## Tests

- `test/pc/pc-link.py`, with emulators: `show` equals what kshell shows; `log` with over 100 lines, whole; two commands; a `ValueError` for 256 bytes and for a newline; kshell already open (opened with `type`) stays open, and one opened by the call closes, after which a request works again.
- After a crash of the test's crasher (`start_crasher`): `kshell("show")` and `kshell("log")`, the second with the CRASH line in its answer, twice in a row.
- With the invented board (a line made by the test): a board crashed before; `restart`; no answer at all, within a short limit; the computer crashes in the middle of a command.
- `test/pc/pc-link-tool.sh`: one command, several, an unknown one (status 0, with kshell's text), `exit` in the middle, Ctrl-C during a slow command. After each, programs run again: a request is answered.
- With `--nano` in `test/pc/pc-link.py`: `kshell("show")` equals the list of `parts()`.

## Documents

- `doc/user/pc-link.md`: a section "kshell": examples, that the programs pause meanwhile, what stays open. If the tool is killed with `kill -9`, kshell stays open and the programs paused; `kshell exit` closes it. An emulator without a terminal ends after a crash as soon as nobody is connected, so there only the script that was connected can look; the tool can on the Nano, and on an emulator with a terminal.
- `doc/internals/pc-tool.md` "Kshell": the two calls.

## Left open

Nothing.
