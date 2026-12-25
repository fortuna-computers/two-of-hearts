# Emulator

The kernel running on a Linux PC as an ordinary program. It is the same `kernel/` as on
the board, over the PC's version of the [platform interface](platform.md), in
`platform/pc/`. So far it starts, logs and stops; it has no devices or programs yet.

## Starting and stopping

```sh
make run               # builds and starts it
make run DIR=/tmp/two  # with another folder
```

The [log](kernel-log.md) goes to the terminal:

```
0.000 platform: PC, 32 MB, folder /home/ana/.two-of-hearts
0.000 kernel: Two of Hearts 62afaea
0.000 kernel: started
^C1.426 kernel: stopped
```

Ctrl-C, or SIGTERM, stops the [drivers](drivers.md) and then the emulator, with status 0. A second Ctrl-C while it is stopping
ends it at once. `kill -9` is the power cut.

A restart runs the same program again from zero, with the same options and process number.

## Options

The program is `build/pc/emulator`.

- `--dir PATH`: the emulator's folder.
- `--help`: shows the options.

A wrong option ends it with status 2; a folder it can't use, with status 1.

## The folder

Each emulator has a folder for what belongs to it: `~/.two-of-hearts`, unless `--dir` says
another. It is created if missing, but not the folders above it.

The file `lock` in it holds the process number of the emulator that is using it. A second
emulator in the same folder is refused, so to run several, give each its own. The lock
ends with the program, also after `kill -9`; the file stays, and does no harm.

## Crashes

A kernel crash logs the reason, then the thread and the functions that led to it, and ends
the program with status 134. A memory fault, a stack that ran out and the misuse of a lock
are kernel crashes too.

```
0.000 kernel: CRASH: memory fault at 0x0
thread kernel, called from:
build/pc/emulator(+0x35c7) [0x562959e415c7]
build/pc/emulator(platform_halt+0x17) [0x562959e41667]
build/pc/emulator(kernel_crash+0xbe) [0x562959e40775]
build/pc/emulator(+0x2c76) [0x562959e40c76]
/lib/x86_64-linux-gnu/libc.so.6(+0x3fdef) [0x7fc6c3612def]
build/pc/emulator(write_to_null+0xf) [0x562959e404ff]
```

The first lines are the crash code itself. `static` functions appear only as an address;
this gives their name and line:

```sh
addr2line -f -e build/pc/emulator 0x2c76
```

Under `gdb` it stops at the fault itself:

```sh
gdb -ex run build/pc/emulator
```

## Tests

```sh
make test          # all of them
make test-threads  # under ThreadSanitizer, without the crashes
```

- `test/platform/`, `test/kernel/`: only common code, so they can also run on the board.
- `test/pc/`: only for the PC.

Each test is a program with its own `kernel_main`, or a script that runs such programs.
They run all at once, each with an empty home folder, so they never touch
`~/.two-of-hearts`. A test passes if it prints `RESULT: ok` and ends with status 0 within
30 seconds.
