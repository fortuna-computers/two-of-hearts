# PC tool

`scripts/pc-link.py` looks into a running [emulator](../internals/emulator.md), or the
[Nano](#the-nano), from a terminal of the PC: its log, and its drivers and modules. It also
[copies files](#files) between the two, [runs programs](#programs) there, [types](#keyboard-and-mouse), and takes
[screenshots](#screenshots).
It has the words of [kshell](kshell.md), but the
programs go on running meanwhile.

```sh
scripts/pc-link.py show                  # the drivers and modules
scripts/pc-link.py show sound            # the values and actions of one
scripts/pc-link.py show sound.volume     # one value, and what it can be
scripts/pc-link.py set sound.volume 40   # changes a value
scripts/pc-link.py do sound              # the actions of one
scripts/pc-link.py do sound restart      # runs an action
scripts/pc-link.py log                   # the log, until Ctrl-C
scripts/pc-link.py log --seconds 10      # the log of the next 10 seconds
scripts/pc-link.py ls /sd                # what is in a folder
scripts/pc-link.py cp song.mp3 :/sd/     # copies files, also back
scripts/pc-link.py rm /tmp/a.txt         # removes files
scripts/pc-link.py run hello.prog        # runs a program of the PC there
scripts/pc-link.py type "hello"          # types; also key and mouse
scripts/pc-link.py screenshot shot.png   # saves what the screen shows
scripts/pc-link.py kshell "show fs"      # runs a command of kshell
scripts/pc-link.py kshell                # kshell there, in this terminal
scripts/pc-link.py restart               # restarts the computer
scripts/pc-link.py test lock user/files  # runs tests, each in a new emulator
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
scripts/pc-link.py --nano reset        # pulls the reset line, and waits until the board answers
scripts/pc-link.py --nano reset --log  # shows the log from the first line, until Ctrl-C
```

- `reset` works also when the board is stuck or has crashed. `restart` asks the board to do it.
- If another session holds the [lock of the board](../internals/nano.md#the-lock-of-the-board), it fails and
  says who.
- It needs `pyserial`, in the Python that runs it.
- `make nano-log` is `reset --log`, `make nano-kshell` is `kshell`, and `make nano-test` builds the
  tests and is `test`. They use the Python of ESP-IDF, which has `pyserial`.
- `log` goes on by itself when the board restarts, and shows all from the first line.
- If the board had crashed before the command, it says so. `kshell log` then shows why.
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
  The line that is being typed in kshell doesn't change.

## Files

```sh
scripts/pc-link.py ls /sd                 # what is in a folder
scripts/pc-link.py ls -l /sd              # also type, size, date and marks
scripts/pc-link.py cp song.mp3 :/sd/      # to the computer
scripts/pc-link.py cp :/sd/song.mp3 .     # and back
scripts/pc-link.py cp -r photos :/sd/     # a folder, with all that is in it
scripts/pc-link.py cp :/sd/a :/tmp/a      # both on the computer
scripts/pc-link.py rm /tmp/a.txt          # -r for folders
```

In `cp`, a path that begins with `:` is of the computer, and any other is of the PC. At least one must have it. `ls`
and `rm` only know the computer, so there it isn't needed. Paths of the computer are always full. A file of the PC
whose name begins with `:` is `./:name`.

If some files fail, each has a line that says why, the others go on, and the status is 1.

### ls

Folders end in `/`, and a link shows where it leads. Of a path that isn't a folder, it shows its own line. The date is
in UTC.

```
$ scripts/pc-link.py ls -l /sd
link               2026-12-28 14:31  best -> /sd/music/2026
folder             2026-12-28 14:30  music/
file    4,182,016  2026-12-28 14:31  song.mp3  (read only)
```

Directly in `/` and `/dev` everything is called a folder, as [in kshell](kshell.md#files-and-other-resources).

### cp

- Into a folder that exists, a copy keeps its name. Otherwise the last path is its new name. One that ends in `/`
  must be a folder that exists, and so must the target of several files.
- **A file that is there is replaced, without asking**, but not one that is `read only`. A folder is joined with one
  that is there.
- `photos/.` is what is in `photos`, without the folder itself.
- **Nobody sees half a file.** It is written as `song.mp3.copying`, and gets its name when it is whole. After an error
  or Ctrl-C that part is removed. `kill -9`, or a cable that is pulled, may leave it, for you to remove.
- What a link leads to is copied, not the link. A link at the target is replaced, unless it leads to a folder: then the
  copy goes in there. A link to a folder that it is in is skipped.
- What isn't a file, a folder or a link is skipped too, and is an error.
- The mark `executable` goes along, both ways. The date doesn't.
- `/tmp` can have `A` and `a`, and names that a card or the PC [can't](../internals/folder.md#names). On a card `A` and
  `a` are one file, so the second replaces the first.
- If it takes more than a second, a terminal shows what is being copied, how much of all is done, and the speed.

Between two paths of the computer, [the kernel copies](../internals/copy.md), at its own speed. A folder is then not
joined with one that has something in it: that is an error. Links inside it stay links.

On the Nano, 1 MB goes to `/tmp` in 9 s and comes back in 4, and 50 small files take 1.4 s.

### rm

It removes **without asking**. A folder needs `-r`, also an empty one. Of a link, what it leads to stays. What is
directly in `/`, such as `/sd`, can't be removed, and then nothing in it is.

## Programs

`run` runs a program there as if it were here: its output, its input and its result are those of this terminal.

```sh
scripts/pc-link.py run build/pc/test/programs/hello.prog one two   # a file of the PC, with two arguments
scripts/pc-link.py run :/sd/hello.prog                             # one of the computer
scripts/pc-link.py run --keep :/sd/server.prog                     # only starts it, and shows its number
sort names.txt | scripts/pc-link.py run :/sd/count.prog > out.txt
```

- A file of the PC is copied to `/tmp` there, as `run-1234-hello.prog`, and removed as soon as it has started. In the
  log its name is `run-1234-hello`.
- The program must be for that computer: those for the Nano are in `build/nano/programs`.
- All that follows the file is the program's, also what looks like an option. So `--keep` goes before it.
- **Output**: what the program writes to its [`output`](../internals/process.md#what-a-program-inherits) and `error` comes
  here as it is, to the standard output and the standard error. What it writes to the log doesn't: see [`log`](#log).
- **Input**: what is typed or piped here is its `input`. Ctrl-D, or the end of the file, ends it.
- **Ctrl-C** sends it ["stop"](../internals/process.md#signals). If it is still there after 2 s, or at a second Ctrl-C, it is
  ended by force. A third one leaves without waiting for that.
- If this command dies, also by `kill -9`, the program is stopped too.
- A program that it started may go on with the same output. `run` doesn't wait for that one.

With `--keep` the program goes on after the command, without input or output. `rm` can't end it: use
[`kill` of kshell](kshell.md#programs-and-threads), with the number.

The status is the program's result:

| Status | When |
|---|---|
| 0 to 255 | its result. If it isn't in this range, 1, and a line says it |
| 1 | it crashed, and the line of the log is shown, with the function; or it can't be started, or the link ended |
| 130 | it was stopped. One that listens to "stop" and then returns gives its result |

## Keyboard and mouse

They type and use the mouse for the program that reads the
[keyboard](../internals/input.md#devkeyboardevents) or the [mouse](../internals/input.md#devmouseevents) there:

```sh
scripts/pc-link.py type "hello"                    # only that, without Enter
scripts/pc-link.py key EN                          # Enter
scripts/pc-link.py key c+C DN DN F4                # one after the other
scripts/pc-link.py mouse 412 230 click
scripts/pc-link.py mouse 10 10 down 200 50 up      # drags
scripts/pc-link.py mouse 400 300 wheel -3
```

- If no program reads that device, nothing is sent, and the status is 1.
- This isn't for kshell, which has [its own command](#kshell).
- What is still held when the command ends is released.

**`type`** sends the text as it is, so `\n` in it is two characters. The layout of the computer doesn't matter: any
character can be typed. The PC doesn't know with which keys that layout types a symbol, so `!` comes as a key `!`,
without Shift. A program that needs the real keys gets them with `key s+1`. Capital letters have their Shift.

**`key`** takes the [names of the keys](../internals/input.md#names-of-the-keys), such as `EN`, `F4` or `A`. Before a
`+` go the letters of what is held meanwhile: `c` Ctrl, `s` Shift, `a` Alt, `w` Windows, so `cs+T` is Ctrl+Shift+T. The
key `+` is `+`, and with Ctrl `c++`.

**`mouse`** does its words in order:

| Word | |
|---|---|
| two numbers | puts the pointer there: from the left, and from the top |
| `click`, `right`, `middle` | clicks with that button; `click` with the left one |
| `double` | two clicks with the left one |
| `down`, `up` | presses the left button, releases it |
| `wheel N` | turns the wheel N steps up, or down if negative |

## Screenshots

```sh
scripts/pc-link.py screenshot shot.png
scripts/pc-link.py --nano screenshot shot.png
```

It saves what the screen shows as a PNG, with one pixel for each pixel of the screen, also in the
[text mode](../internals/drivers.md#the-text-mode). It says nothing when it works.

- The name must end in `.png`. A file that is there is replaced.
- In the text mode the PC draws the characters itself, as the computer does. The cursor, if visible, is always
  drawn, although on the monitor it blinks.
- While [kshell](#kshell) is open it fails, as the other commands. In the emulator,
  [`make screenshot`](../internals/emulator.md#screenshots) still works then, and with a stuck kernel.
- In the size for games, 320x240, the picture has 320x240 pixels, not the 2x of the monitor. In the text mode it fails
  then, with "the size of the screen kept changing"; in the emulator, `make screenshot` works.
- With the video on a card without a framebuffer there is only a screenshot of the text mode.
- A picture that a program is drawing may come out half drawn.
- On the Nano, at 960x540, a picture takes about 2 s, and the text mode about 0.2 s.

## log

It shows what is written from then on, not what came before. When an emulator ends or restarts, it
says so, and waits for another one in the same folder:

```
12.081 kernel: stopped
-- the emulator ended or restarted; waiting for it --
-- connected again --
```

With `--seconds N` it ends by itself after N seconds, with status 0, also while it waits. The same for
`--nano reset --log --seconds N`. To see what came before, there is `kshell log`, which ends at once.

It looks twice a second, so the first lines after a restart may be missing. They are in the
emulator's own terminal.

What is shown in kshell comes too, without its colors.

The board says only at which position a program crashed. With `--nano`, the log shows the function and the
line instead, if the program is in `build/nano/programs` and ESP-IDF is installed. `make nano-kshell`
shows both lines:

```
3.120 program: ERROR: bad-read (3) crashed: read from 0x8, in position 0x178
3.120 program: ERROR: bad-read (3) crashed: read from 0x8, in crash, bad-read.c:8
```

After a crash it shows the report and leaves the emulator, so that one without a terminal can end. One
with a terminal stays in kshell there, and the log connects to it again.

## kshell

It runs commands of [kshell](kshell.md#commands) and shows their answers, whole and without colors.
Each argument is one command:

```
$ scripts/pc-link.py kshell "help log" heap
kshell> help log
usage: log
shows the kernel's log
kshell> heap
total                 33554432 bytes    32.0 MB
free                  32494636 bytes    30.9 MB
largest free piece    32494636 bytes    30.9 MB
```

With only one command, there is no line with its name.

- **The programs are paused meanwhile.** At the end, also after an error or Ctrl-C, kshell closes and
  they go on. If kshell was already open, it stays open.
- To let them run between two commands: `kshell ps "run 2000" ps`. One `run` must end within the 30 s
  below: for more, give several, or use
  [`computer.kshell("run 60000", seconds=90)`](../internals/pc-tool.md#kshell) in a Python script.
- If somebody has the [editor](kshell.md#the-editor) open there, kshell doesn't answer, and the command ends after 10 s
  with an error. Their text stays.
- `exit`, `restart` and `off` can only be the last command. `restart` doesn't wait until the computer
  answers again. `off` gets no answer: the command ends with an error, on the Nano after 30 s.
- If kshell answers with an error, the status is still 0: the command ran.
- A command has 30 s. After that it may be kshell that waits for an answer, about
  [something stuck](kshell.md#when-something-is-stuck): look in `make nano-kshell`, or in the
  emulator's terminal.
- After `kill -9`, or if something stuck keeps kshell from closing, it stays open and the programs
  paused. `kshell exit` closes it.

[`ps 12` of kshell](kshell.md#programs-and-threads) has only the position of each thread in its program, on both
computers. `kshell "ps 12"` shows the function and the line in its place:

```
            at decode, player.c:12
```

In a library its name stays at the end, as in `at add, numbers.c:12 of numbers.1`, here and in the log.

- With the emulator, the names are those of the program and libraries that run, and need `addr2line`.
- With `--nano`, they are those of the program and libraries in `build/nano/programs`, `build/nano/lib` and `build/nano/bin`, and need
  ESP-IDF.
- The position stays if the program or library isn't found or has no debug information, if there is no `addr2line`, or if the
  emulator runs different programs or libraries of that name.
- Only in a command that begins with `ps`. Kshell without commands shows the position.

It also works after the kernel has crashed, and then leaves kshell open. That is for the Nano, and an
emulator with a terminal. One without a terminal ends after a crash as soon as nobody is connected, so
only the [script](../internals/pc-tool.md#kshell) that was connected can look.

Without commands, `kshell` makes this terminal that of kshell there. It shows all that the computer
writes, with the names of the functions if it crashes, and sends each key at once, also Ctrl-C.

- Ctrl-\ opens kshell, and on the Nano so does the button BOOT.
- Ctrl-] leaves. Kshell stays as it was: if it is open, the programs stay paused.
- It doesn't restart the computer. When the emulator ends or the cable is gone, it says so and ends.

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

It runs some of the kernel's own tests, which `test/tests.txt` lists, or [user tests](../internals/pc-tool.md#user-tests),
which are the files of `test/user/`. It needs `make test-build`.

```
$ scripts/pc-link.py test lock queue
ok      lock
ok      queue
RESULT: ok
```

- Each test gets a new emulator with a temporary folder, so `--dir` doesn't count. As many run at once as the PC has cores.
- For one that fails, what the emulator wrote is shown. A crash is a failure, with its report.
- What follows a `:` in a name goes to the test as an argument. `user/files` is all the tests of `test/user/files.py`, and
  `user/programs:stuck` only one of them.
- `test` without a name does nothing here.
- `--limit SECONDS`: the most that each test of the kernel may take, 150 if not given.
- `--program FILE`: another emulator, such as `build/pc-threads/emulator`. The tests are those of the folder `tests`
  beside it, and [fit only it](../internals/emulator.md#how-a-test-runs).

With `--nano` they run on the board, one after the other, and it flashes them first if needed
([Nano](../internals/nano.md#tests)). `make nano-test` builds them and does this.

- A name stands for all the tests of the board that start with it. Without names all of them run, but for those that
  [run only by name](../internals/nano.md#which-tests-the-board-runs).
- Flashing needs the Python of ESP-IDF.
- `--flash`, without names, only flashes them, if needed.
- `--limit` and `--program` don't count.

## Status

| Status | When |
|---|---|
| 0 | it was done; also `log` after Ctrl-C or its `--seconds` |
| 1 | it was refused, nobody reads the keyboard or mouse, a test failed, the kernel crashed, or nobody answers |
| 2 | wrong arguments |

`run` gives [that of the program](#programs), and any command 130 after Ctrl-C, but `log`.

The reasons go to the standard error output.
