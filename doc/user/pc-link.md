# PC tool

`scripts/pc-link.py` looks into a running [emulator](../internals/emulator.md), or the
[Nano](#the-nano), from a terminal of the PC: its log, and its drivers and modules. It has the words of [kshell](kshell.md), but the
programs go on running meanwhile.

```sh
scripts/pc-link.py show                  # the drivers and modules
scripts/pc-link.py show sound            # the values and actions of one
scripts/pc-link.py show sound.volume     # one value, and what it can be
scripts/pc-link.py set sound.volume 40   # changes a value
scripts/pc-link.py do sound              # the actions of one
scripts/pc-link.py do sound restart      # runs an action
scripts/pc-link.py log                   # the log, until Ctrl-C
scripts/pc-link.py restart               # restarts the computer
scripts/pc-link.py test lock             # runs a test of the kernel, in a new emulator
```

It needs what `make` builds, from the same version as the emulator.

## Which emulator

The one that uses `~/.two-of-hearts`, or another folder with `--dir`, before the command:

```sh
scripts/pc-link.py --dir /tmp/two show
```

Only one of these commands, or [scripts](../internals/pc-tool.md), can use an emulator at a time. A
second one ends, and says which process is the first. So `log` in one terminal keeps `show` out of
another.

## The Nano

With `--nano`, before the command, it uses the board at the other end of the Type-C cable. `--port`
gives another port than `/dev/ttyACM0`. All the commands are the same, and there is one more:

```sh
scripts/pc-link.py --nano show
scripts/pc-link.py --nano --port /dev/ttyACM1 log
scripts/pc-link.py --nano reset     # pulls the reset line, and waits until the board answers
```

- `reset` works also when the board is stuck or has crashed. `restart` asks the board to do it.
- It needs `pyserial`, in the Python that runs it.
- Don't use the port with `make nano-kshell` or `make nano-log` at the same time: each would get a part
  of what the board writes.
- `log` goes on by itself when the board restarts, and shows all from the first line.
- If the board had crashed before the command, it says so. `make nano-kshell` then shows why, with
  kshell's command `log`.
- The names of the functions in a crash need the program that is on the board in `build/nano`.

## show, set and do

They show the same as [in kshell](kshell.md#drivers-and-modules), without colors: a value that isn't
normal is followed by what would be.

```
$ scripts/pc-link.py show sound.volume
* volume  100  in percent, until the driver restarts
  it can be set to a number from 0 to 100
$ scripts/pc-link.py set sound.volume 400
sound.volume must be a number from 0 to 100
```

- A text with spaces goes between quotes, and before one that starts with `-` goes `--`:
  `set PART.VALUE -- -x`.
- A command waits at most 30 s for an answer. An action may still be going on after that.
- While kshell is open there, nothing answers. The command ends after 5 s and says so.
  It also leaves some odd characters in the line that is being typed in kshell: Ctrl-U erases them.

## log

It shows what is written from then on, not what came before. When an emulator ends or restarts, it
says so, and waits for another one in the same folder:

```
12.081 kernel: stopped
-- the emulator ended or restarted; waiting for it --
-- connected again --
```

It looks twice a second, so the first lines after a restart may be missing. They are in the
emulator's own terminal.

What is shown in kshell comes too, without its colors.

After a crash it shows the report and leaves the emulator, so that one without a terminal can end. One
with a terminal stays in kshell there, and the log connects to it again.

## Crashes

If the kernel crashes during another command, the command shows the report, and ends with status 1.
Both add the names of the functions that the report has only as addresses:

```
0.216 kernel: CRASH: memory fault at 0x0
thread pc-link-work, called from:
build/pc/emulator(+0x11de3) [0x5556cc1de3]
    run_action at kernel/introspection.c:266
```

## restart

It restarts the computer, and ends when it answers again, or after 10 s with an error.

## test

It runs some of the kernel's own tests, which `test/tests.txt` lists. It needs `make test-build`.

```
$ scripts/pc-link.py test lock queue
ok      lock
ok      queue
RESULT: ok
```

- Each test gets a new emulator with a temporary folder, so `--dir` doesn't count. As many run at once as the PC has cores.
- For one that fails, what the emulator wrote is shown. A crash is a failure, with its report.
- What follows a `:` in a name goes to the test as an argument.
- `--limit SECONDS`: the most that each may take, 150 if not given.
- `--program FILE`: another [test build](../internals/emulator.md#the-test-build), such as
  `build/pc-threads/emulator-tests`.

## Status

| Status | When |
|---|---|
| 0 | it was done; also `log` after Ctrl-C |
| 1 | it was refused, the kernel crashed, or nobody answers |
| 2 | wrong arguments |

The reasons go to the standard error output.
