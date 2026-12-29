# The PC tool: `run` (3.6c2)

Goal: runs a program there, as if it were here: its output, input and result. After 3.5c3 and 7.6b.

Decisions: as in 3.6c1.

## Pipes in the package

```python
program = computer.start_program(path, ..., pipes=("input", "output", "error"))
program.input.write(b"hello\n"); program.input.close()
program.output.read(seconds=5)
program.wait_output("ready", seconds=5)      # like wait_log
```

- Each is a stream created as a pipe in `pc-link`'s `shared` (7.6b), with a name that isn't used again. Both ends are opened, the name is removed, the program inherits its end by the label, and the PC closes that one right after the start, also when the start fails. If it forgot, the output would never end.
- `wait_output` keeps what it has read, for the next one and for the error message. It raises when the program ended without the text.

## The command

```sh
scripts/pc-link.py run build/pc/test/programs/hello.prog one two
scripts/pc-link.py run :/sd/hello.prog
scripts/pc-link.py run --keep :/sd/server.prog
```

- A file of the PC goes to `/tmp/run-N-NAME`, N random, and is removed right after the start: `process_start` has read it whole (7.8a3). A program for the other platform gets the kernel's error, and for the Nano a hint at `build/nano/programs`.
- Everything after the file is the program's, also `--keep`.
- `output` goes to the standard output and `error` to the standard error, as bytes, as they come. What is typed or piped here goes to `input`, and its end closes the pipe. A thread for each. A program that closed its `input`: ours is no longer read.
- **The status**: the program's result, from 0 to 255 (others: 1, with a line saying it); 1 after a crash, with the crash line of the log and the function's name as `log` gives it; 130 when stopped.
- **Ctrl-C**: "stop"; if it is still there after 2 s, `end`. A second Ctrl-C: `end` at once. Output goes on being shown until it ends.
- `--keep`: `keep=True`, without pipes; prints its number and ends. The file in `/tmp` is removed all the same.
- The output is read to its end before the status is given, but at most 1 s after the program ended: a child of it may still have the pipe.
- The link ends: status 1, and the reason.

## Tests

New `test/programs/echo-input.c`, if 7.8b2 left none that does it: copies `input` to `output` until the end, then returns 3.

`test/pc/pc-link.py`: the pipes; 1 MB through `echo-input`, compared; `wait_output` with a program that crashes. `test/pc/pc-link-tool.sh`: `echo hi | run`; the status; a crash; Ctrl-C with a program that listens to "stop", one that doesn't and `stuck.prog`; `--keep`, and it's still in `/proc` afterwards; `/tmp` is empty after each; a text file as the program. On the Nano by hand: `hello` and `echo-input`.

## Documents

`doc/user/pc-link.md`: "Programs". `doc/internals/pc-tool.md`: pipes. Code map.
