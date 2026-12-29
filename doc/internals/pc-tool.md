# PC scripts

The Python package `scripts/pc_link`, with which a script or a test on the PC starts or joins an
[emulator](emulator.md), or uses the [Nano](nano.md), follows its log, and looks into its kernel over
the [PC link](pc-link.md). [scripts/pc-link.py](../user/pc-link.md) is made with it.

It needs only Python's standard library, for the Nano also `pyserial`, and `make`, which builds the packet code: the kernel's
own C files, in `build/pc/libpc-link.so`.

- [A script](#a-script)
- [Starting and joining](#starting-and-joining)
- [The Nano](#the-nano)
- [The log](#the-log)
- [Parts, values and actions](#parts-values-and-actions)
- [Kshell](#kshell)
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

**`Emulator.start(program, folder, options=(), environment=None, seconds=30)`** runs `program`
with `--dir folder` and the `options`, such as `["--no-card"]`. `environment` has variables to add.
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
the crash the link sends no more packets, only what `type` sends. If the board had crashed before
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

`computer.type("\x1c")` opens [kshell](../user/kshell.md), and then `type("show fs\r")` types in
it. What it shows comes in the log; `wait_log("kshell> ")` finds its prompt, as long as nobody used `cd`.

While it is open, requests wait, and that time doesn't count towards their limit. It counts in
`wait_log`.

## Exceptions

All are a `LinkError`.

| Exception | When |
|---|---|
| `Refused` | The kernel answered with an error. `name` is such as `ERROR_NOT_FOUND`, `text` the same in words, and `said` the reason that came with it, or empty |
| `Crashed` | The kernel crashed. `report` is the whole report |
| `LinkEnded` | The computer said goodbye, is silent, or closed the link; or nobody is there |
| `OtherVersion` | The computer and `libpc-link.so` were built from different versions |
| `InUse` | Another script is using that computer; the message says which |
| `TimeLimit` | What was waited for didn't come in time |

A name or text that can't fit in the request is a `ValueError`.

When the kernel crashes or the link ends, every call that is waiting ends at once with that
exception, and so does each one made later. The object doesn't connect again: make another.

A crash is noticed by its line in the log, `kernel: CRASH: `. The report is that line and what
follows, until nothing comes for 0.5 s or the link closes. Kshell can then be used: `type` still
works until `close`, and `wait_log` with `after_crash=True`.

`computer.functions.explain(line)` gives the lines to show after one of the report: the name of the
function, when the report has only its address. Call it before `close`, since for an emulator it reads
the program from its process. It needs `addr2line`; for the Nano that of ESP-IDF, which it finds
without loading IDF, and the same program in `build/nano`.

`computer.functions.name_place(line)` gives a line of the log back, with the function and the line of the
source where the Nano wrote only the position at which a program crashed. Any other line stays as it is.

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
| `link.py` | `Link`: requests and text over any line, and the exceptions |
| `port.py` | The Nano's serial port. Only this one needs `pyserial` |
| `functions.py` | `EmulatorFunctions` and `NanoFunctions`: names for the addresses in a crash report |
| `terminal.py` | The tool's command `kshell`: the bytes of the line, without a `Link` |
| `board_tests.py` | The tool's `--nano test`: flashing, resets, and the marks of `test/tests.txt` |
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
- **At most 32 requests** are on their way to the kernel, its own limit. The others wait here.
- **A restart while kshell is open** can't be noticed by the packets, so on a cable the first line
  of the kernel, `kernel: Two of Hearts `, ends the link.

The tests are in `test/pc/pc-link.py`, also for the Nano with [`--nano`](nano.md#tests), and those of the tool in `test/pc/pc-link-tool.sh`.
