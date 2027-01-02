# PC scripts

The Python package `scripts/pc_link`, with which a script or a test on the PC starts or joins an
[emulator](emulator.md), or uses the [Nano](nano.md), follows its log, looks into its kernel, and uses
its files, databases, programs, keyboard and mouse over the [PC link](pc-link.md).
[scripts/pc-link.py](../user/pc-link.md) is made with it.

It needs only Python's standard library, for the Nano also `pyserial`, and `make`, which builds the packet code: the kernel's
own C files, in `build/pc/libpc-link.so`.

- [A script](#a-script)
- [Starting and joining](#starting-and-joining)
- [The Nano](#the-nano)
- [The log](#the-log)
- [Parts, values and actions](#parts-values-and-actions)
- [Files](#files)
- [Streams and blocks](#streams-and-blocks)
- [Databases](#databases)
- [Programs](#programs)
- [Keyboard and mouse](#keyboard-and-mouse)
- [Screenshots](#screenshots)
- [Any call](#any-call)
- [Kshell](#kshell)
- [User tests](#user-tests)
- [Exceptions](#exceptions)
- [One user](#one-user)
- [How it works](#how-it-works)

## A script

```python
import sys
sys.path.insert(0, "scripts")
from pc_link import Emulator

with Emulator.start("build/pc/emulator", "/tmp/two") as computer:
    computer.wait_log("kernel: started", seconds=10)
    print(computer.value("sound.volume").text)
    computer.change("sound.volume", "40")
    computer.run("sound", "restart")
    for part in computer.parts():
        print(part.name, part.state)
```

All the calls can be used from several threads at the same time.

## Starting and joining

**`Emulator.start(program, folder, options=(), environment=None, seconds=30, empty=False)`** runs `program`
with `--dir folder` and the `options`, such as `["--no-card"]`. `environment` has variables to add.
With `empty` it is an [empty start](emulator.md#how-a-test-runs).
The folder is created, but not those above it. It returns when the emulator can be reached, which is
before the kernel has started: wait for a line of the log.

At the end of the `with`, or with `close()`, the emulator is stopped with SIGTERM, and after 10 s
with SIGKILL. `computer.process` is its `subprocess.Popen`, and `returncode` there says how it
ended.

**`Emulator.join(folder="~/.two-of-hearts", seconds=0)`** connects to one that is running, and
leaves it running. With `seconds` it waits up to that long until the emulator answers, also if
another script is using it. Give it after a restart:

```python
try:
    computer.run("pc-link", "restart")
except LinkEnded:
    pass
with Emulator.join(folder, seconds=10) as computer:
    ...
```

## The Nano

```python
from pc_link import Nano

with Nano.join() as board:
    print(board.part("fs").state)
```

- **`Nano.join(port="/dev/ttyACM0", seconds=0)`** connects to the board as it is, without a reset.
  `seconds` is as in `Emulator.join`.
- **`Nano.start(port="/dev/ttyACM0")`** resets it first, so its log is whole. It returns at once: wait
  for `kernel: started`.

All else is the same as with an emulator, but `close` always leaves the board running.

The board stays as it is after a crash, and there only kshell reads the cable, which drops packets. So after the line of
the crash the link sends no more packets, only what `type_in_kshell` sends. If the board had crashed before
`join`, the first request opens kshell there, and ends with `Crashed`, whose report is then only
`the board has crashed; make nano-kshell shows why`. If kshell was already open, it ends with
`LinkEnded` after 5 s. [`kshell`](#kshell) makes no request, and works there.

## The log

- `computer.log`: the complete lines so far, as a list. After `start` it has all of them, from the
  first; after `join`, only those written since. What kshell shows is there too.
- `computer.wait_log(text, seconds=30, after=0)` waits for a line that contains `text`, and returns
  it. A line that had already come counts. For only new ones, take `after=len(computer.log)` before
  doing what causes the line. After a crash it raises `Crashed`, unless `after_crash=True`, for what
  kshell shows then.
- `computer.read_output()`, only of an emulator after `start`: all that it wrote so far, as one text, also after it has
  ended, until `close`.
- `computer.follow_log()` gives each line as it comes, first those that had already come. After the
  last one it raises `Crashed`, when the report is complete, or `LinkEnded`.

The log doesn't disturb anything: the connection for requests is only opened by the first request.

## Parts, values and actions

These are the operations of [introspection.h](introspection.md), and the answers are its structs, as
plain objects with the same names. Texts are `str`, and what is 0 or 1 there is 0 or 1 here.

| Call | Gives |
|---|---|
| `part("sound")` | an `IntrospectionPart` |
| `parts()` | all of them |
| `value("sound.volume")` | an `IntrospectionValue` |
| `values("sound")` | all those of a part |
| `items("fs.mounted")` | each `IntrospectionItem` of a list |
| `action("sound", "restart")` | an `IntrospectionAction` |
| `actions("sound")` | all those of a part |
| `change("sound.volume", "40")` | the value as it is now |
| `run("sound", "restart", ...)` | what the action said; the arguments are texts |

`parts`, `values`, `items` and `actions` ask as the script goes through them.

Every request has a limit of 30 s; `change` and `run` take another with `seconds=`. After it the
action may still be going on in the computer, and its answer is ignored.

## Files

```python
computer.write_file("/tmp/a.txt", b"hello")
print(computer.read_file("/tmp/a.txt"))
computer.make_folder("/tmp/b")
computer.move_file("/tmp/a.txt", "/tmp/b/a.txt")
for entry in computer.list("/tmp/b"):
    print(entry.name, entry.size)
```

All paths are the computer's, and full.

| Call | |
|---|---|
| `read_file(path)` | all its bytes. A [database](database.md#as-text) gives its text, in TOML |
| `write_file(path, data)` | creates it, or replaces what is in it, and returns when it is safe on the disk |
| `list(path)` | what is in a folder: a list of `Entry` |
| `entry(path)` | the `Entry` of one thing. A link isn't followed |
| `make_folder(path)` | the folder that it is in must be there |
| `remove(path)` | a file, a link or an empty folder, and whatever else its folder lets go |
| `copy_file(a, b, replace=False)`, `move_file` | both paths are on the computer, which does it alone. Folders too. No time limit |

- An `Entry` has `name`, `type`, `size`, `date`, `executable` and `read_only`, as [the folder tells
  them](folder.md#a-folder-as-a-database). What a type doesn't have is `None`.
- An error of `write_file`, such as a full card, may leave a part of the file.
- After Ctrl-C a copy goes on until the link closes, which cancels it.
- On the Nano, 1 MB goes to `/tmp` at 123 KB/s, and comes back at 270.
- Several threads can use files at once, but their whole files [take turns](#how-it-works).

## Streams and blocks

```python
from pc_link import CREATE, READ, WRITE

with computer.open_stream("/dev/log") as log:
    print(log.read(seconds=5))
with computer.open_block("/tmp/data", WRITE | CREATE) as block:
    block.write(100, b"in the middle")
    print(block.read(0, 200))
```

The second argument is how to open it: `READ`, if there is none, or `WRITE`, which can read too, with `CREATE`, `NEW`,
`EMPTY` and `END` joined to it, as in [stream.h](stream.md#files).

A `Stream`:

- `read(size=4096, seconds=30)` waits until there is something, and gives what there is, or one
  [message](stream.md#bytes-and-messages). At the end it is `None`, since a message may be empty. If nothing comes in time
  it raises `TimeLimit`; `seconds=None` is no limit. It never gives more than 4,096 bytes, and a longer message is a
  `Refused`.
- `write(data, seconds=30)` returns when all is in. The limit is for each 4,096 bytes. More than that goes in several
  pieces, which in a stream of messages are several messages.
- `move(position)`: where the next read or write of a file begins.
- If two threads read one stream, the second waits for the first. The same for writing.

A `Block` has `read(position=0, size=None)`, up to the end without a size, `write(position, data)`, whose position can be
`AT_END`, `size()` and `resize(size)`. The data can have any size.

Both, and databases, have `flush()`, `close()`, `path`, and `handle`, their number for [any other call](#any-call). The end
of the `with` closes them. A script that forgets has them closed with the computer, by `close` or the end of its `with`.
But if that ends with an exception, nothing more is saved.

## Databases

```python
with computer.open_database("/tmp/game.toml", WRITE | CREATE) as game:
    game["name"] = "Ana"
    game["players"] = {}
    game["players/1"] = 100
    print(game.keys(""), game["players/1"], "score" in game)
    del game["name"]
```

It opens whatever is a [database](database.md): one of a module, a file, or a folder.

- **Values** are `bool`, `int`, `float`, `str` and `None`. Setting `{}` or `[]` makes an empty object or list. Reading
  an object or list is a `TypeError`: `keys` says what is in it.
- **`keys(inside="")`** gives the names, as a list. In a [key](database.md#keys) some characters are written in another way:
  `make_key("a/b", "size")` is `"a~1b/size"`.
- **Others see the changes** after `flush()`, or the end of the `with`, where a refusal of the module is raised. After an
  exception in the `with` they are forgotten, as by `undo()`.
- `move(key, new_key, to=None, replace=False)`, where `to` is another open database; `get_comment(key)`;
  `set_comment(key, text)`, where `None` removes it.
- `subscribe(key="")` gives a `Stream` that has an empty message after a [change](database.md#hearing-of-changes).
- A text over 3,800 bytes doesn't fit in the link. The error says so: read such a database with `read_file`.
- A file that isn't valid TOML or JSON is a `Refused` that says the line.

## Programs

```python
with computer.open_stream("/tmp/out", WRITE | CREATE) as output:
    program = computer.start_program("/tmp/hello.prog", "one", "two",
                                     inherited={"output": output})
end = program.wait(seconds=30)
print(program.number, end.how, end.result)
```

**`start_program(path, *args, env=None, folder="/", inherited=None, keep=False, pipes=())`** starts the program in a file of the
computer. `args` come after its name, which is added; `env` is a `dict`; `inherited` says what it finds open, by
[label](process.md#what-a-program-inherits). It is told to stop when the link ends, also after `kill -9` of the script,
unless `keep`.

A `Program` has its `number`, and:

- `wait(seconds=30)`: waits for its end. `how` is `"finished"`, with the `result`, `"crash"` or `"stopped"`. It raises
  `TimeLimit` if the program goes on, and can then be called again, by several threads too. `seconds=None` is no limit.
- `ask_to_stop()`: sends ["stop"](process.md#signals). `end()`: ends it by force. Neither waits, and neither complains if
  it has already ended.

`"unknown"` means that it ended, but the news were lost. The queue of these news has 4 KB, and only `wait` takes them
out, so it happens to who starts more than about 200 programs before waiting for any.

### Pipes

```python
program = computer.start_program("/tmp/echo-input.prog", pipes=("input", "output", "error"))
program.input.write(b"are you ready\n")
print(program.wait_output("ready", seconds=5))
program.input.close()
print(program.output.read(seconds=5))
```

`pipes` says which of `"input"`, `"output"` and `"error"` are a [pipe](memory-stream.md#pipes) between the script and the
program. Our ends are the `Stream`s `program.input`, `program.output` and `program.error`, or `None`.

- `read` of `output` and `error` gives `None` when all who had them have ended or closed them: also a program that this
  one started and gave them to.
- `program.input.close()` is the end of its input. A write when nobody reads it any more is
  `ERROR_STREAM_NO_READER`.
- A pipe holds 4 KB, and then the program waits until the script reads. To send much and read much, use two threads.
- **`wait_output(text, seconds=30)`** waits until the program writes `text` to its `output`, and returns all up to it, as
  `str`. The next call goes on after it. If the time passes, `TimeLimit`; if the output ends before, a `LinkError` that
  says how the program ended. Both messages have what it wrote. What came after the text is kept for the next
  `wait_output`, and `output.read` doesn't give it.
- They stay open until they are closed, or the computer is.

The pipes are created in the [`shared`](process.md#shared) of `pc-link`, and their names removed before the program starts.
With `keep`, the program goes on after the script, but the pipes don't.

## Keyboard and mouse

```python
computer.wait_keyboard_reader(seconds=5)
computer.type("Olá!\n")
computer.press("c+C")
computer.click(412, 230)
computer.drag((10, 10), (200, 50))
```

They write in [`/dev/keyboard/events`](input.md#devkeyboardevents) and [`/dev/mouse/events`](input.md#devmouseevents),
for the program that reads them. **With nobody reading, all is dropped**, without an error, so wait for the reader
first.

| Call | |
|---|---|
| `type(text)` | types it. `\n` is Enter, and `\t` Tab |
| `press(key)` | presses and releases a key: `"EN"`, `"A"`, or `"cs+T"` for Ctrl+Shift+T |
| `hold(key)`, `release(key)` | only one of the two. What is held is in the messages of the other keys |
| `move_mouse(x, y)` | puts the pointer there |
| `click(x, y, button="l")` | moves there first. Without a position, it clicks where the pointer is |
| `drag(start, end, button="l")` | from one position to another |
| `hold_button(button="l")`, `release_button` | only one of the two |
| `wheel(steps)` | up, or down if negative |
| `wait_keyboard_reader(seconds=30)`, `wait_mouse_reader` | until a program reads it, or `TimeLimit` |

- Keys have the [names of `input`](input.md#names-of-the-keys). A letter can also be small.
- Buttons are `"l"`, `"m"` and `"r"`. A double click is two clicks, one after the other.
- **Symbols have no Shift** in `type`, since the PC doesn't know with which keys the layout types them: `!` is the key
  `!`. For the real keys, use `press("s+1")`, which has no character for the same reason.
- `press` gives the character of a key only if it is sure: of a letter, also with Shift; of a digit or symbol without
  Shift; and of the space. With Ctrl, Alt or Windows there is none.
- A wrong name is a `Refused`, `ERROR_BAD_REQUEST`, with the message that the kernel didn't take. What was pressed for
  it is released.
- When 64 messages wait, they wait for the reader.
- Each stream is opened at its first use and stays open until the end of the `with`, which releases what is still held.

## Screenshots

```python
picture = computer.screenshot()
picture.save("shot.png")
```

`screenshot()` gives what the screen shows as a `Picture`:

| | |
|---|---|
| `width`, `height` | the size of the screen |
| `pixels` | `bytes`, line after line, one for each pixel: the number of a color |
| `colors` | a list of `(red, green, blue)`, each from 0 to 255 |
| `save(path)` | writes it as a PNG with a palette |
| `Picture.load(path)` | reads a PNG that `save` wrote: 8 bits, a palette, no filter. Any other is a `ValueError` |

- With a picture showing, it reads [`/dev/screen/screenshot`](screen.md#devscreenscreenshot): 256 colors.
- In the text mode it reads [`/dev/screen/text`](screen.md#devscreentext), and the PC draws the characters with
  the kernel's own code and font (`platform/shared/text-grid.c`), in the C library that the package loads: 16
  colors. The cursor is always lit.
- If the size of the screen changes in the middle, it starts again, at most 3 times.
- It raises `LinkError` if no screen has come yet, or if the mode has no picture that can be read.

## Any call

```python
handle = computer.link.call("stream_open", "/dev/log", READ, 0)
```

`link.call(name, ...)` makes any of the [calls for resources](pc-link.md#calls-for-resources), with the arguments of that
table, limits in milliseconds, and returns the results: one alone as itself, several as a tuple. `link.begin` is the same
without waiting: it returns a `Pending`, whose `wait()` gives the results, so several can be on their way at once.

- They wait 30 s for the answer, or `seconds=`, where `None` is no limit. A call that has a limit of its own gets 30 s
  more than that one.
- After an error, `results` of the `Refused` has what the call gave all the same, such as how much was written.

## Kshell

```python
print(computer.kshell("show fs"))
computer.close_kshell()
```

- **`computer.kshell(command, seconds=30)`** runs a command of [kshell](../user/kshell.md) and returns
  its answer: whole lines, without colors. It opens kshell if needed, which may take up to 10 s more,
  and leaves it open, so the programs stay paused. A command has at most 255 bytes and no control
  characters, or it is a `ValueError`. Without an answer in time it raises `TimeLimit`.
- **`computer.close_kshell()`** closes it, only if it was `kshell` that opened it. After a crash it
  does nothing.
- After `kshell("exit")` the next command opens it again. `kshell("restart")` returns an empty text
  when the computer restarts. The object is then over, as with every restart.
- Both work after a crash, when all else raises `Crashed`: `kshell("log")`. If the kernel crashes
  during the command, it raises `Crashed`, and the next one works. A board that had crashed
  before `join` works too.

How the two sides talk is in [kernel-kshell.md](kernel-kshell.md#commands-from-a-script).

To act as a person instead:

`computer.type_in_kshell("\x1c")` opens [kshell](../user/kshell.md), and then `type_in_kshell("show fs\r")` types in
it. What it shows comes in the log; `wait_log("kshell> ")` finds its prompt, as long as nobody used `cd`.

While it is open, requests wait, and that time doesn't count towards their limit. It counts in
`wait_log`.

### A kshell that opens by itself

If the cable loses bytes, the Nano may take a part of a packet for text, and the byte `1c` in it for Ctrl-\. Then kshell
opens, and all requests wait, without a limit. It happens when much data goes in both directions at the same time, as
when a script writes large pieces to a stream while another thread reads a file. `computer.link.paused` tells, and
`computer.type_in_kshell("exit\r")` closes it; the requests then go on.

## User tests

Tests that use the whole system from the PC, as a user does, the same in the emulator and on the Nano. They are in
`test/user/`, a file for each subject. Whoever builds something that a user can see adds a test there. This is
`test/user/mouse.py`, whole:

```python
"""The mouse: its events reach the program that reads them."""
from pc_link import Ended
from pc_link.user_test import check, on_board, program_file, soon


@on_board
def test_events(computer):
    computer.write_file("/tmp/read-events.prog", program_file("read-events"))
    program = computer.start_program("/tmp/read-events.prog", "/dev/mouse/events", pipes=("output",))
    program.wait_output("ready\n", soon())
    computer.move_mouse(412, 230)
    computer.click()
    computer.wheel(2)
    computer.wheel(-1)
    lines = program.wait_output("w-\n", soon()).splitlines()
    check(lines == ["@412 230", "l+", "l-", "w+", "w+", "w-"], f"all, in order: {lines}")
    program.ask_to_stop()
    end = program.wait(soon())
    check(end == Ended("finished", 0), f'"stop" ends it: {end}')
```

```
$ scripts/pc-link.py test user/files user/programs:stuck
ok      user/files (1 test)
ok      user/programs:stuck (1 test)
RESULT: ok
```

A new file needs no list: `make test`, `test-threads` and `test-memory` find it, and `nano-test` if a test in it has a
mark for the board.

**A test** is a function `test_*`, which gets a `computer`. They run in the order of the file, and each has a link of its
own. After each one, the programs that it left are ended, and all in `/tmp` is removed.

- **`check(condition, text)`** ends the test if the condition is false. Any exception is a failure too.
- **`program_file(name)`** gives the bytes of a program of `test/programs/`, for this computer. `read-events` writes to its
  `output` what comes in the stream of its argument, each message as a line, after the line `ready`, until "stop".
- **`library_file(name)`** gives those of a library of `test/libraries/`, by its whole name, such as `user-test.1`.
- **`soon()`** is the limit, in seconds, for what should come at once: 60 in the emulator, 10 on the Nano. Only what hangs
  reaches it. Wait for an event, never for a fixed time.
- **`@not_threads`** before a test leaves it out of `make test-threads`, where a program that never calls the kernel can't
  be ended.
- **`@on_board`** before a test runs it on the Nano too. Without it, only the emulator does: the board's time is short, so
  there go only a few, for what the board may do differently.
- **`@by_name`**, in its place, runs it there only when `make nano-test` gets its name or that of its file.
- Use only `/tmp`, not the card, which on the Nano has the user's files. What can only be on the card, such as a library,
  gets a name that nobody else uses, and is removed in every outcome. Don't open kshell.
- **`@restarts`** before a test that restarts the computer: it returns after the link has ended, and the runner waits
  until the computer answers again. No other test restarts it.

**Without [init](init.md)**, which would have the keyboard and the screen: the emulator gets `--no-init`, and on the Nano
`do init stop` comes right after each start. Whoever tries by hand a program that reads the keyboard also needs one of the
two.

**Without the [search for a keyboard](bluetooth.md#the-start-without-a-keyboard)**, whose message would cover the last rows
of the screen: after each start, `end_keyboard_search(computer)` turns Bluetooth off for a moment, unless the search is
already `done`, and puts the setting back. A test needs to do nothing.

### Pictures

**`check_picture(computer, expected)`** fails unless the screen shows exactly that picture. `expected` is a
[`Picture`](#screenshots), or the name of one in `test/user/pictures/`, without `.png`.

```python
black = Picture(960, 540, bytes(960 * 540), [(0, 0, 0)])
check_picture(computer, black)
```

- What is compared is the color of each pixel as it is seen, not its number in the palette. A color of `expected` must
  be one that the screen has: each part a multiple of 17.
- **The computer compares by itself**, with `test/programs/check-picture.c`, and sends the picture only when it is wrong:
  about 0.2 s on the Nano, and 2.2 s for a wrong one (960x540). In the text mode the PC draws the picture and compares
  it, as `screenshot` does.
- A wrong one leaves `came.png`, `expected.png` and `difference.png` (what came, in grays, with the wrong pixels in red)
  in `build/pictures/<file>-<test>/`, and the failure says how many pixels differ and where the first is. Another size
  has no `difference.png`. The folder is emptied before the test runs again.

**Calculate the expected picture in Python** where that can be done. A stored one gets in like this: run the test with its
name, which fails and saves `came.png`; **look at it**, copy it to `test/user/pictures/`, and show it to Andre in the
conversation, without waiting for his approval.

**In the emulator** each file gets a new one, with an empty card, at the same time as the kernel's tests. **On the
[Nano](nano.md#tests)** they come after the kernel's, all in one normal start.

For a test that fails, its line and what went wrong are shown, then what its programs wrote to their pipes, and the log:

```
FAILED  user/programs (1 of 3 tests)
        stuck:
            test/user/programs.py:61: failed: by force: Ended(how='finished', result=0)
            the log:
                3.120 pc-link: PC connected
```

After a crash of the kernel the log has the report, and the next test gets a new emulator, or the board after a reset.

`scripts/pc_link/user_test.py` runs them: `run_file(path, connect)` for one file, where `connect` gives a new link to a
computer. Its own tests are in `test/pc/pc-link.py`.

## Exceptions

All are a `LinkError`.

| Exception | When |
|---|---|
| `Refused` | The kernel answered with an error. `name` is such as `ERROR_NOT_FOUND`, `text` the same in words, `said` the reason that came with it, or empty, and `results` what [the call](#any-call) gave all the same |
| `Crashed` | The kernel crashed. `report` is the whole report |
| `LinkEnded` | The computer said goodbye, is silent, or closed the link; or nobody is there |
| `OtherVersion` | The computer and `libpc-link.so` were built from different versions |
| `InUse` | Another script is using that computer; the message says which |
| `TimeLimit` | What was waited for didn't come in time |

A name or text that can't fit in the request is a `ValueError`, and so is the use of something closed. A value of a type that can't be sent is a
`TypeError`.

When the kernel crashes or the link ends, every call that is waiting ends at once with that
exception, and so does each one made later. The object doesn't connect again: make another.

A crash is noticed by its line in the log, `kernel: CRASH: `. The report is that line and what
follows, until nothing comes for 0.5 s or the link closes. Kshell can then be used: `type_in_kshell` still
works until `close`, and `wait_log` with `after_crash=True`.

`computer.functions.explain(line)` gives the lines to show after one of the report: the name of the
function, when the report has only its address. Call it before `close`, since for an emulator it reads
the program from its process. It needs `addr2line`; for the Nano that of ESP-IDF, which it finds
without loading IDF, and the same program in `build/nano`.

`computer.functions.name_place(line)` gives a line of the log back, with the function and the line of the
source where the Nano wrote only the position at which a program crashed, also in a library. Any other line stays as it is.

`computer.functions.name_positions(text)` gives the answer of a command of kshell back, with the function and the line
in place of each position of [`ps 12`](../user/kshell.md#programs-and-threads). Any other text stays as it is.
`computer.kshell` doesn't call it; `scripts/pc-link.py` does, for `ps`. For an emulator it reads the file of the program
or library from `/proc/PID/fd`, where it is open as `/memfd:NAME`, so it is the one that runs. For the Nano the files are
`NAME.prog` and, of a library, `NAME`, in `build/nano/programs`; those of `/rom/lib` and `/rom/bin` are in `build/nano/lib`
and `build/nano/bin`.

## One user

Only one script at a time can use a computer. Each takes a lock, a file in `$XDG_RUNTIME_DIR`, or in
`/tmp`, whose name comes from the real path of the emulator's socket or of the board's port. The file has the number and the
command line of the process that holds it. Linux frees the lock when that process ends, also after
`kill -9`; the file stays, and does no harm.

Programs that aren't made with this package, such as `socat`, don't take the lock. If one is
connected, requests end with `LinkEnded`, after 5 s without an answer.

## How it works

| File | What it has |
|---|---|
| `computer.py` | `Emulator`, `Nano`, and `Computer`, what doesn't depend on the kind |
| `resources.py` | The part of `Computer` for files, streams, blocks and databases |
| `programs.py` | The part of `Computer` for programs, and how it hears of their ends |
| `input.py` | The part of `Computer` for the keyboard and the mouse |
| `picture.py` | `Picture`, and the part of `Computer` for the screen |
| `values.py` | Writes and reads the arguments and results of the calls for resources |
| `link.py` | `Link`: requests and text over any line, and the exceptions |
| `file_commands.py` | The tool's commands `ls`, `cp` and `rm` |
| `run_command.py` | The tool's command `run`: a thread for each pipe, and Ctrl-C |
| `port.py` | The Nano's serial port. Only this one needs `pyserial` |
| `functions.py` | `EmulatorFunctions` and `NanoFunctions`: names for the addresses in a crash report and in `ps 12` |
| `terminal.py` | The tool's command `kshell`: the bytes of the line, without a `Link` |
| `board_tests.py` | The tool's `--nano test`: flashing, resets, and the marks of `test/tests.txt` |
| `board_lock.py` | The tool's part of the [lock of the board](nano.md#the-lock-of-the-board) |
| `kernel_tests.py` | Finds the files of the kernel's own tests, and [sends and runs them](emulator.md#how-a-test-runs) |
| `user_test.py` | What the [user tests](#user-tests) use, and what runs a file of them |
| `nano_link.py` | Links one of those tests for the address where the [board](nano.md#tests) puts it |
| `structs.py` | The structs of the messages, in Python |
| `library.py` | Loads `libpc-link.so`; `PC_LINK_LIBRARY` gives another path |
| `library.c` | The part of that library that isn't the kernel's |

- **A thread for each link** does all the reading and writing, in the loop of
  [connection.h](pc-link.md#connectionh), so the connection stays alive while the script does
  something else. The other threads leave their requests in a queue and wake it.
- **The line** is any object with `fileno`, `read`, `write` and `close`, so the same `Link` works
  over a socket and a cable. `read` gives nothing only when the other side has closed the line.
- **After `start`** the log is read from a file that gets the emulator's output, because the socket
  has only what is written after the connection. The packets go over the socket all the same.
- **The structs are written twice**, in C and in Python. `library.c` has a table with the place and
  size of each field in C, and `structs.py` compares itself with it when it is loaded. If they
  differ, the import fails with the name of the field. The numbers of the headers aren't repeated:
  Python takes them from a table in `library.c`. A new error, field or operation goes there too.
- **The calls for resources** aren't written twice: `values.py` takes their numbers and letters from the kernel's
  `signatures.c`, which is in the library.
- **A whole file** goes through a block, in pieces of 4,096 bytes at given positions, 16 on their way at once, so their
  order doesn't matter. After an error, those on their way are waited for before it is raised. `list` asks for the details
  of 16 names at once in the same way.
- **Blocks take turns** to read and write, those of one `Computer`. While the Nano sends 4 KB it doesn't take in what arrives,
  and its memory for that, 4 KB too, overflows. The lost packets would be sent again, but what is left of one may be
  taken for keys, and [open kshell](#a-kshell-that-opens-by-itself).
- **The ends of programs** come in the [`signals`](process.md#signals) of `pc-link`, which the first `start_program` opens.
  Of the threads in `wait`, one reads them and tells the others; when it leaves, another takes its place. After 1 s without
  news it looks for the program in `/proc`, since a message can be lost.
- **At most 32 requests** are on their way to the kernel, its own limit. The others wait here.
- **A restart while kshell is open** can't be noticed by the packets, so on a cable the first line
  of the kernel, `kernel: Two of Hearts `, ends the link.

The tests are in `test/pc/pc-link.py`, also for the Nano with [`--nano`](nano.md#tests), and those of the tool in `test/pc/pc-link-tool.sh`
and, for its files and programs, `test/pc/pc-link-files.py` and `test/pc/pc-link-run.sh`.
