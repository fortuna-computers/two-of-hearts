# The Python package: files, databases and programs (3.5c3)

Goal: a script on the PC uses resources in short lines. After 3.5c2.

Decisions: as in 3.5c1. What there is today: `doc/internals/pc-tool.md`; `scripts/pc_link/link.py` (`Link.request` makes only `introspect`), `computer.py` (`Computer`).

## Below: `Link.call`

`link.call("stream_open", path, how, limit, seconds=...)` returns the results as a tuple, one alone as itself. It takes the letters of each call from `signatures.c`, through `library.c`: `scripts/pc_link/values.py` writes and reads them, with `struct`.

- `Refused` gets `results`, for calls that give something with the error.
- A call with a limit of its own waits here 30 s longer than that limit; with `FOREVER`, without a limit. Ctrl-C works meanwhile.
- `library.c`: the numbers `OPEN_READ`..., `WAIT_READ`..., the `DbType`s, `FOREVER`, `AT_END`, `PC_DATA_MAX`, and any `ERROR_` that is missing.

## For scripts (`resources.py`, `programs.py`)

```python
computer.write_file("/tmp/a.txt", b"hello")
computer.read_file("/tmp/a.txt")                    # bytes, whole
for entry in computer.list("/tmp"):                 # name, type, size, date, executable, read_only
    print(entry.name, entry.size)
computer.remove("/tmp/a.txt"); computer.make_folder("/tmp/b")
computer.copy_file(a, b, replace=False); computer.move_file(a, b)     # both on the computer

with computer.open_stream("/dev/log", READ) as log:
    log.read(seconds=5)                             # also write(data), move(position)
with computer.open_block(path, READ | WRITE) as block:
    block.read(position, size)
with computer.open_database("/proc/1/info") as info:
    info["name"]; info["a/b"] = 3; info.flush(); info.keys(""); info.subscribe("")

program = computer.start_program("/tmp/hello.prog", "one", "two", env={}, folder="/",
                                 inherited={"output": stream}, keep=False)
program.number
program.wait(seconds=30)      # Ended: how ("finished", "crash", "stopped"), result
program.ask_to_stop()         # "stop" to its signals
program.end()                 # by force: removes /proc/N
```

- Types: `bool`, `int`, `float`, `str`, `None`; `{}` and `[]` make an empty object or list. A longer text than the link carries: read the database as text, and say so in the error.
- **Whole files** go through a `Block`, in pieces of `PC_DATA_MAX` at given positions, 16 on their way at once, so their order doesn't matter. This needs a call that doesn't wait: `Link.begin(...)`, whose result has `wait()`; `call` is both. A write begins with `OPEN_CREATE | OPEN_EMPTY` and ends with `res_flush`. After an error, the ones on their way are waited for before it is raised.
- A stream isn't read by two calls at once here: their answers could come in any order.
- `list` asks for the details of up to 16 names at once, and keeps the order.
- **`wait`**: `/proc/N/signals` of `pc-link` tells of all its children. The first `wait` or `start_program` opens it, once for each `Computer`. Who waits reads it and notes the end of every child it hears of, also of one whose number isn't known yet; the others that wait are told with a `Condition`. Someone else takes over the reading when that one leaves. Messages lost because nobody read (4 KB, about 200): after a time limit of 1 s without news, look whether `/proc/N` is still there; if not, `Ended("unknown")`.
- `pc-link`'s own number: the one in `/proc` whose `info` has the name `pc-link` and an empty path. Kept.
- `close()` closes what the script left open, so databases are saved, then says goodbye. After an exception in the `with`, databases aren't saved: `db_undo` first.

## Tests

`test/pc/pc-link.py`, with emulators, and those marked for the board with `--nano`:

- Everything above, each once; names with spaces, `é` and `~`; an empty file, one of 4,096 bytes, one more, and 1 MB, compared; a card that is full, in the emulator.
- 8 threads with a file each. A read that waits, and another thread that writes to it.
- 20 programs whose ends come in another order; two threads that wait for different ones; a `wait` that passes its limit, then another that works.
- `with` left by an exception: nothing saved, programs over, also after `kill -9` of the script.
- The time for 1 MB to the Nano and back, for `doc/`. Expected 130 to 220 KB/s (`modules/kernel/pc-link.md` "Measured on the cable"); below 100, look at why before going on.

## Documents

`doc/internals/pc-tool.md`: "Files", "Databases", "Programs", each with an example. Code map.
