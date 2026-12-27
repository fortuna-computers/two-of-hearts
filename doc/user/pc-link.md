# PC tool

`scripts/pc-link.py` looks into a running [emulator](../internals/emulator.md) from another terminal
of the PC: its log, and its drivers and modules. It has the words of [kshell](kshell.md), but the
programs go on running meanwhile. It doesn't reach the Nano yet.

```sh
scripts/pc-link.py show                  # the drivers and modules
scripts/pc-link.py show sound            # the values and actions of one
scripts/pc-link.py show sound.volume     # one value, and what it can be
scripts/pc-link.py set sound.volume 40   # changes a value
scripts/pc-link.py do sound              # the actions of one
scripts/pc-link.py do sound restart      # runs an action
scripts/pc-link.py log                   # the log, until Ctrl-C
scripts/pc-link.py restart               # restarts the computer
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
- While kshell is open in the emulator, nothing answers. The command ends after 5 s and says so.
  It also leaves some odd characters in the line that is being typed in kshell: Ctrl-U erases them.

## log

It shows what is written from then on, not what came before. When the emulator ends or restarts, it
says so, and waits for another one in the same folder:

```
12.081 kernel: stopped
-- the emulator ended or restarted; waiting for it --
-- connected again --
```

It looks twice a second, so the first lines after a restart may be missing. They are in the
emulator's own terminal.

What is shown in kshell comes too, without its colors.

After a crash it shows the report and leaves, so that an emulator without a terminal can end. One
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

## Status

| Status | When |
|---|---|
| 0 | it was done; also `log` after Ctrl-C |
| 1 | it was refused, the kernel crashed, or no emulator answers |
| 2 | wrong arguments |

The reasons go to the standard error output.
