# The connection from Python (3.6a1)

Goal: a Python package with which scripts and tests connect to an emulator and make requests. After 3.5a2. The commands for the user are 3.6a2.

Decisions: `modules/kernel/pc-link.md` "The PC tool is in Python, with the packet code in C", "Small choices of the module and the tool".

## The library in C

`$(BUILD)/libpc-link.so`: `kernel/pc-link/packet.c`, `connection.c`, `kernel/crc32.c`, `kernel/error.c` and `scripts/pc_link/library.c`, with `-fPIC -shared` and without `SANITIZE` (Python isn't built with it). In `all`.

`library.c`: makes and frees a `Connection`, reads its fields (`state`, `end`, `other_version`, `resent`, `missed`), and has a table with the name, offset and size of every field of the structs of `introspection.h`, plus `INTROSPECTION_VERSION`, made with `offsetof` and `sizeof`.

## The package `scripts/pc_link/`

Only Python's standard library.

- `library.py`: loads the `.so` (`PC_LINK_LIBRARY`, else `build/pc/`; without it: "run make first") and declares its functions.
- `structs.py`: the structs as `ctypes.Structure`. When loaded, it compares each field with the C table, and refuses to go on with the name of the first that differs.
- `link.py`: `Link`, over anything with `fileno`, `read`, `write` and `close`. It has a thread of its own, because the board closes the connection after 5 s of silence, whatever the script is doing. Requests can be made from several threads.
- `computer.py`: `Emulator`, later also `Nano` (3.5b).

What a script writes:

```python
with Emulator.start(program="build/pc/emulator", folder=tmp) as computer:   # or Emulator.join(folder)
    computer.wait_log("kernel: started", seconds=10)
    computer.value("sound.volume").text
    computer.change("sound.volume", "40")
    computer.run("sound", "restart")
    for part in computer.parts(): ...
```

- `start` runs it with `--dir`, and at the end of the `with` stops it (SIGTERM, after 10 s SIGKILL). `join` connects to one that runs, and leaves it running.
- Errors, each its own exception: `Refused` (the `Error`'s name and text, and what the answer said), `Crashed` (with the whole report), `LinkEnded` (goodbye, silence, closed), `OtherVersion`, `InUse`, `TimeLimit`. Every wait ends at once with `Crashed` or `LinkEnded` when that happens.
- Every request has a time limit, 30 s unless said otherwise.
- **A crash**: a line of text with `kernel: CRASH: `. The report is that line and all that follows, until 0.5 s of silence or the end of the connection.
- **While kshell is open** (state paused) requests wait, and their time doesn't count. The text goes on.
- **A restart while paused**: the line `kernel: Two of Hearts ` in the text ends the connection as `LinkEnded`.
- **The hello** is sent only at the first request. The log needs none.
- **One user**: before connecting, `flock` on a file for this computer in `$XDG_RUNTIME_DIR`, or `/tmp`, named after the socket's or port's real path; the file has the process number and its command line, for the message of `InUse`. Linux frees the lock if the process dies.
- The socket's path may be too long: connect through `/proc/self/fd/<folder>/link`.

## Steps

1. The library, `structs.py`, `link.py`.
2. `computer.py`.
3. The test, in the Makefile's `SCRIPTS` (`make test` and `make test-threads`, where the emulator is slow and the library isn't checked).
4. Documents: a new page `doc/internals/pc-tool.md` (writing a script, each class and exception, the lock), linked in `README.md`; `pc-link.md` names it as the example of the PC's side. The Code map.

## Tests

`test/pc/pc-link.py`, executable, prints `RESULT: ok` and ends with 0, as `test/run.sh` wants. `BUILD` says which emulator.
- The example above; every part, value and action read; an item of a list.
- `Refused` for a value out of limits, with its text; for a name that doesn't exist.
- 20 threads making 100 requests each.
- The script does nothing for 7 s: still connected.
- A second `join` from another process: `InUse`, with the number of the first. After a `kill -9` of the first it works.
- The emulator killed: `LinkEnded` in less than 1 s. Restarted with the action: `LinkEnded`, then a new `join` works.
- A kernel crash: `Crashed` with the whole report, also in a call that was waiting. The program for it is `test/pc/pc-link.c` (3.5a2) run with another `TEST_CASE`, as `test/pc/computer.h` does: a kernel whose fake part has the actions `crash` and `wait`. With the link connected kshell opens then, so the emulator goes on until the script ends it.
- Kshell opened and closed through the text, with a request waiting.
- A field moved in a copy of the C table is noticed (test the comparing function alone).
