# Nano

The kernel on the board, a Waveshare ESP32-P4-Nano. It is the same `kernel/` as in the
[emulator](emulator.md), over the Nano's version of the
[platform interface](platform.md), in `platform/nano/`. That version uses FreeRTOS and the
rest of ESP-IDF. So far its only drivers are those of the
[I2C bus](#the-i2c-bus), the [sound](#sound), the [clock](#the-clock), the [NVRAM](#nvram), the [monitor](#graphics),
the [USB port](#usb), the
[microSD card](#the-microsd-card), the [network](#network), and the [C6](#the-c6), the chip with the
radio, for [Bluetooth](#bluetooth) and [Wi-Fi](#wi-fi).

## Building and running

These need ESP-IDF in `~/esp/esp-idf` (or `IDF_PATH`), and the Nano's Type-C port connected
to the PC. The rest of the `Makefile` works without IDF.

```sh
make nano        # builds
make nano-flash  # builds, flashes it with the files of /rom, and starts it
make nano-log    # resets the board and shows its log until Ctrl-C
make nano-kshell # kshell on the board, without a reset
```

The first build downloads Espressif's USB host and their library for the C6 from
`components.espressif.com`, in the exact versions of
`platform/nano/main/idf_component.yml`; IDF keeps a copy for the next ones.

While another session holds the [lock of the board](#the-lock-of-the-board), all but `make nano` fail.

`PORT` is the serial port, `/dev/ttyACM0` if not given: `make nano-log PORT=/dev/ttyACM1`.

```
0.002 platform: Nano, 32 MB, memory protection on, program 8b2a6ea62
0.002 kernel: Two of Hearts 0826e80
0.003 rom: 1 file, 315 bytes, version 0826e80
0.006 drivers: i2c_bus: added I2C bus
0.006 drivers: i2c_bus: started (2 ms)
0.006 rtc: the time is lost, until it is set
0.006 drivers: rtc: added P4 clock
0.006 drivers: rtc: started (0 ms)
0.009 drivers: nvram: added flash NVRAM
0.009 drivers: nvram: started (2 ms)
0.010 kernel: started
```

`program` has the first digits of the program's hash, by which the PC knows what is flashed.

The [log](kernel-log.md) goes out at 3 Mbit/s. IDF's own messages appear among its lines,
but only when something is wrong.

## The lock of the board

`scripts/board-lock.sh` lets one session at a time have the board, also from other git worktrees
of the same computer:

```sh
scripts/board-lock.sh take "dev 5.3" 30       # waits up to 30 minutes for it
BOARD_OWNER="dev 5.3" make nano-test          # uses the board as its holder
scripts/board-lock.sh release "dev 5.3"
scripts/board-lock.sh show                    # who holds it, or "free"
scripts/board-lock.sh take --now "dev 5.3"    # also takes it from a session of the queue
```

**Who goes first.** A name that begins with `queue ` is a session of the queue, which works alone. Any other name is a
session with Andre.

- While a `take` of a session with Andre waits, no session of the queue gets the board. One that holds it finishes first.
- `take --now` is for when Andre will use the board by hand. It takes the lock from a session of the queue at once, and
  then waits for the command that still uses the board. Another session with Andre is waited for, as without `--now`.
- If that command doesn't end in 5 minutes, `take --now` says whose it is and ends with status 1. The lock is then
  already of the new name.
- When a session of the queue loses the lock, its `scripts/pc-link.py --nano` ends within about a second, with status 1 and
  `the board was taken by 'dev 5.3': take it again and repeat the whole test`. While it flashes, it finishes that
  first. `make nano-flash` and the programs of `bringup/` always run to their end.

- While it is held, `scripts/pc-link.py --nano` and the targets of both `Makefile`s that use the
  board fail and say who holds it, unless `BOARD_OWNER` has the same words as `take`.
- While it is free, they work without `BOARD_OWNER`. They look only when they begin: a lock taken
  later doesn't stop them, except `pc-link.py` of the queue, as above.
- In the queue, `log` and `reset --log` of `pc-link.py --nano` need [`--seconds`](../user/pc-link.md#log).
- The lock stays until it is released, also if the session that took it has ended.
- A script that uses `Nano` of [`pc_link`](pc-tool.md) by itself, or `esptool`, isn't stopped, and `take --now`
  doesn't see it.

The files are in `.claude/` of the main folder, which `scripts/board-lock.sh folder` prints. `TEST.lock` says who holds
the board. The others are always empty, and only locked with `flock`, which ends with the process that has it:

| File | Who locks it |
|---|---|
| `TEST.first` | each `take` of a session with Andre, while it waits |
| `TEST.using` | each command that uses the board, from before it looks at the lock until it ends |
| `TEST.guard` | whoever changes `TEST.lock`, for that moment |

## The flash

The 16 MB are divided by `platform/nano/partitions.csv`, the same for the OS and the tests:

| Partition | Starts at | Size | |
|---|---|---|---|
| | 0 | 64 KB | what starts the chip, and this table |
| `nvs` | 0x10000 | 64 KB | the values of the [NVRAM](#nvram) |
| `kernel` | 0x20000 | 2 MB | the kernel, copied to PSRAM at the start |
| `rom` | 0x220000 | 13.9 MB | the [image of `/rom`](rom.md#the-image) |

- The kernel must fit in its 2 MB, or the build fails. That limit is a decision of Andre's: don't
  enlarge the partition, ask.
- Each build packs the image from `rom/`, and fails if it doesn't fit. The board's tests run with this
  same image: what `test/make-rom.sh` makes is only for the PC. `make nano-flash` writes both the kernel and the image.
- The image is only read by [`platform_rom_read`](platform.md#platform_rom_read), and never
  mapped into memory: while a part of the flash is mapped, each write to the flash stops both
  cores.

## Kshell

`make nano-kshell` makes the terminal that of [kshell](../user/kshell.md) on the board. It shows
what the board writes, with the names of the functions if it crashes, and sends each key at once.
Ctrl-] leaves; kshell stays as it was. Kshell shows on the [monitor](#graphics) too, but after a kernel
crash only here.

- The button BOOT opens kshell, when it is released. A press must take 20 ms, since the
  cable's chip also pulls that pin for a moment whenever a program on the PC opens the port.
- Ctrl-\ sent by the PC opens it too. While kshell is closed, [`pc-link`](pc-link.md#the-module)
  looks for it, and drops all other text that arrives.
- The board keeps at most 4 KB that kshell hasn't read yet, so a longer text pasted while a
  command runs is cut.

BOOT is GPIO 35, which the Ethernet chip also uses.

## The PC link

`scripts/pc-link.py --nano` looks into the running board over the same cable, and restarts it
([PC tool](../user/pc-link.md)); a script does the same with [`Nano`](pc-tool.md#the-nano). The
[packets](pc-link.md) go between the lines of the log.

An interrupt moves what arrives from the port, which holds only 128 bytes (0.4 ms at full speed), to a
buffer of 4 KB in the internal memory (`platform/nano/console.c`). What doesn't fit there is lost,
and so is all that the port holds when it overflows, as when interrupts are masked for long. The
link sends lost packets again; lost keys stay lost. After a crash no interrupt comes, and
[`console_read`](platform.md#console_read) takes the bytes from the port itself.

The same interrupt sends the packets and the log's lines: [`link_write`](platform.md#link_write) and
[`console_send`](platform.md#console_send) fill the port and sleep, and the interrupt fills it again each
time fewer than 32 bytes are left. A log line waits in memory for the packet that is leaving, at most
14 ms, and a packet for the line, at most 1 ms. If the port sends nothing for a second, it is a
kernel crash, `the cable stopped sending`. A crash cuts the packet or line off; the log's lines that wait come right
after, then its report. A crash and kshell write without the interrupt: `console_write` waits for the
port, and works at any time.

No driver has the port, and programs can't use it: it is only for the log, kshell and the link.

## The I2C bus

The driver `i2c_bus` (`platform/nano/i2c_bus.c`) has the bus of the sound chip (the codec, at
address 0x18), the monitor's EDID (0x50) and the Qwiic connector: SDA is GPIO 7 and SCL GPIO 8,
at 100 kHz for every chip. Programs reach it at [`/dev/i2c`](i2c.md), where the codec and the monitor,
which are the kernel's, can only be read. Modules use it through [`i2c.h`](drivers.md#i2ch).

A driver of a chip on the bus calls it by name, from a thread, and names `i2c_bus_driver` in
its `uses` if it can't work without the bus (`platform/nano/nano.h`):

```c fragment
Error i2c_bus_exchange(uint8_t address, const void *out, size_t out_size,
                       void *in, size_t in_size);
```

It is [`i2c_exchange`](drivers.md#i2c_exchange) without the device, with the same errors, and
`ERROR_GONE` while the driver is stopped. One exchange runs at a time; others wait for their turn.
Each byte takes 90 us, and one that fails ends at most a fraction of a second after that.

- **A stuck bus.** An exchange that ends too late, or leaves a line low, gives `ERROR_NO_ANSWER`,
  and the log has the levels of both lines. A chip that a reset interrupted in the middle of a
  reading may hold SDA low: each start of the driver sends the clocks that free it. If a line is
  still low, the log names it, and the driver fails until `do i2c_bus restart`. The rest of the
  computer goes on.
- **`do i2c_bus scan`** lists the addresses that answer, from 0x08 to 0x77, or says `nobody`. If they
  don't fit in the answer, the log has them all. A monitor may answer at more than 0x50:

```
kshell> do i2c_bus scan
0x18 0x37 0x49 0x50 0x51 0x52 0x53 0x54 0x55 0x56 0x57 0x59
```

## Sound

The driver `sound` (`platform/nano/sound.c`) plays on the board's speaker, through
[`sound.h`](drivers.md#soundh): 48,000 samples a second of 16 bits, one channel, in pieces of 240
(5 ms), of which it holds 6. The samples go over I2S to the codec, an ES8311, and from it to the
speaker's amplifier. `platform/nano/es8311.c` sets the codec up over the
[I2C bus](#the-i2c-bus), which the driver uses.

| Pin | |
|---|---|
| GPIO 13, 12, 10 | the clocks: MCLK (12.288 MHz), BCK, WS |
| GPIO 9 | the samples, the same on both sides |
| GPIO 11 | what the codec sends back, for the test only: left the microphone, right a copy of what it plays |
| GPIO 53 | the amplifier, on when high |

- **The signal to the codec never stops**, with silence when nothing plays. `sound_set_playing`
  only switches the amplifier. The clocks come from the 160 MHz, since the [video](#graphics) needs the APLL.
- **Buffers.** `sound_play` copies the piece into one of 7 buffers, which the DMA plays in a circle.
  An interrupt at the end of each one tells the module that a piece ended or was missing. The DMA
  reads the start of a buffer up to 0.4 ms early, so a piece that comes in the last 0.6 ms of a gap
  waits inside `sound_play` for the next buffer.
- **Volume.** 0 is silent, and 1 to 100 go evenly from -49.5 to 0 dB. `sound_set_volume` answers
  `ERROR_NO_ANSWER` if the codec doesn't, and the volume stays as it was. A start, also after a
  restart, sets it to 100.
- **A kernel crash** switches the amplifier off first of all, or the last 35 ms would repeat until
  the restart.
- **The other four pins are driven as weakly as they can be**: with the default strength, they
  disturbed the I2C lines on the perfboard, and two of three exchanges failed.

The values are [the emulator's](emulator.md#sound): `volume`, `playing` and `gaps`.
`do sound tone` plays 1 kHz for half a second at a quarter of the full scale, to try the speaker,
and says `something is playing` instead if so. The module isn't told, and its calls wait until the
tone ends.

The test `sound` listens with the chip's second I2S port, on the same pins.

## The clock

The driver `rtc` (`platform/nano/rtc.c`) has the chip's own clock, through
[`rtc.h`](drivers.md#rtch). It has no battery:

| | The time |
|---|---|
| a restart by software: kshell's `restart`, that of the PC link or of `/dev/power`, also after a crash | goes on |
| a restart of the driver | goes on |
| the RESET button, `make nano-log`, `scripts/pc-link.py --nano reset`, flashing | is lost |
| no power | is lost |

A clock that lost its time starts at 2000-01-01 00:00 UTC, `rtc_read` says that it isn't trusted,
and the log has `the time is lost, until it is set`. It can't be set to a time before 1970
(`ERROR_BAD_REQUEST`).

## Programs

`platform/nano/load.c` gives a program and its [libraries](platform.md#libraries) their memory, which the [common loader](platform.md#code_load),
`platform/shared/load.c`, fills in, and `code.c`, `gate.S` and `traps.S` run, stop and pause
it. A program can touch only [its own memory](#memory-protection).

A program is an ELF file of 32 bits for RISC-V, linked as `make nano-tests` links those of
`test/programs/` and `test/libraries/` into `build/nano/programs/`. Those of the [C library](c-library.md) are in
`build/nano/lib/`. Nothing in it is believed before it is checked.

### Loading

All the segments go into one block of the PSRAM, with the distances between them that the file asks
for: the program's, then those of each library. Then the addresses in the variables are corrected, and the code is moved from the data's cache to
where both cores can run it. The linker may leave corrections of the types `R_RISCV_RELATIVE`, `R_RISCV_32` and
`R_RISCV_JUMP_SLOT`; any other is refused, with its number in the log. Each file begins at a multiple of 128 bytes, or of more if a
variable asks for it. A program linked with the compiler's own library may need another type: operations with
`double` do, while `float` has its own instructions.

A program's variables must come after the code and the constants, and not within the same 128 bytes, the least
that the processor can protect. The linker does that by itself; a file that doesn't is
`CODE_NOT_A_PROGRAM`, with a line in the log. A library may be in any order. Both are linked with
`-Wl,-z,max-page-size=128`: otherwise the linker leaves 4 to 8 KB between the code and the variables.

### Memory protection

A program runs in the processor's user mode, where it can touch only:

| | |
|---|---|
| its code and constants, and the variables that only the loader fills in | read, run |
| its other variables, and its libraries, whole | read, write, run |
| the stacks of its threads | read, write |
| what the kernel gave it, such as a [mapped block](block.md#from-a-program) | read, and write if it may |
| the kernel's code and constants, and the chip's ROM | read, run |

Anything else ends it as a [crash](#a-program-that-crashes): the kernel's variables, the free memory,
other programs, the flash, the registers of the chip, and the instructions that only the kernel may use,
such as masking the interrupts. The kernel's code run by a program has only the program's rights, so it
fails at the first variable of the kernel. The chip can't hide it and still keep the kernel from writing
over it.

`make nano PROTECTION=0` builds a kernel without it, and so do `nano-flash`, `nano-tests` and `nano-test`:
then programs can touch all of the memory. The first line of the log says `memory protection on` or
`off`. A program's file is the same for both.

- **The areas** are entries of the processor's list (PMP), which `platform/nano/protection.c` describes. It
  replaces IDF's own list. Eight entries are for what the program [was given](platform.md#code_add_memory), one
  each, and so is the stack of each thread but the first, unless the program gave the memory for it. The program's part of the list is written again each time
  it goes on.
- **The libraries** are in the area of the program's variables, so a program can write over its own copy of a library, and
  crash later. The kernel still refuses to write there for it.
- **A call** is the instruction `ecall`. The gate that a program receives is in a page of 128 bytes that
  all programs may run (`traps.S`), and the function where the program starts returns there too. So does the one that
  [interrupts it](#interrupting-a-program).
- **What interrupts a program**, a call, an interrupt or a fault, comes to the tables in `traps.S`, on core
  0. They change to the kernel's stack before anything is saved, so a wrong `sp` in the program damages
  nothing. Then IDF's handlers go on, and believe that the thread was in the kernel. At the start the
  kernel compares these tables with IDF's, and a difference is a kernel crash.

### The two stacks

| Stack | Used by | Size |
|---|---|---|
| the thread's | the program | what `thread_create` was asked for |
| the kernel's | the program's calls | 16 KB, and 2 KB spare below |

A call changes from one to the other, so it works even when the program's stack is nearly full. With
memory protection, the kernel's stack also gets the registers of a program that is interrupted.
At the top of the thread's stack are the kernel's own functions, down to `code_run`, and 3 KB for what still
runs before the program is entered, and after it is over, when [another thread's call](process.md#threads) may still write
to the program's part. Below that is the program's part, which begins with the bytes that
[`code_run`](platform.md#code_run) gives it, such as its arguments.
The lowest part of the thread's stack, about 1.5 KB, isn't the program's: 1 KB is for its registers
after an overflow, and the rest is where FreeRTOS saves the registers of floating point and of the other
coprocessors.

A call that does nothing takes 1.06 us, and 0.64 without memory protection. A line of the log with a
number in floating point uses 790 bytes of the kernel's stack.

**A further thread** of a program ([`code_thread_create`](platform.md#code_thread_create)) has them the other way
round. The program gets a stack apart, with nothing of the kernel in it, since the program's other threads may write
there. The thread's own stack, of 20 KB, has the kernel's functions at the top and serves for the calls below them. So
a further thread takes its stack, rounded up to a power of two, and 22 KB more, with the spare.

If [the program gives the memory](process.md#a-stack-of-the-programs-own) for it, the thread takes only the 22 KB, and
no area. The kernel fills that memory first, to tell later how much was used: 0.09 ms for 64 KB. Without memory
protection its lowest 1 KB isn't for the program.

FreeRTOS finds the limits of a stack, for the guard that notices an overflow, and that save area in
its struct of the task. So a change of stack changes these too, and copies the head of the save area to
the end of the other stack, all with interrupts masked. With memory protection, that happens only when a
program starts and ends, and the guard is off while it runs; without it, at each call. Whoever changes
`gate.S`, or takes another version of IDF, must keep that in mind: `gate.h` has the places of the fields,
checked when `code.c` is compiled.

### A program that crashes

A fault of the processor, or a stack that ran out, ends only the program: `code_run` returns with
`CODE_CRASHED`, and the thread goes on.

| What the program did | `what` |
|---|---|
| read or wrote where it can't, or at an address that isn't aligned | `read from 0x8`, `write to 0x8` |
| went on where there is no code | `read from 0x0` |
| ran an invalid instruction | `invalid instruction` |
| used all of its stack | `stack overflow` |

`where` is `position 0x15e`, counted from the program's start, or `code outside the program`. In a library it is
`position 0x15e of numbers.1`, counted from the start of the library. The
[PC tool](../user/pc-link.md#log) shows the function and the line instead.

The processor saves the registers on the stack in use and calls IDF's handler, before which the linker
puts ours (`fault.c`). If the program's own instructions were running, `code.c` changes the saved
place, so that the thread goes on in `leave_program_crashed` (`gate.S`), which returns to `code_run`.
Otherwise it is a [kernel crash](#crashes), also when the fault is in a call that the program made.

With memory protection, a stack overflow is an access below the program's part of the stack, with `sp`
there too, however far. Below a stack that the program gave is its own memory, so there the overflow goes on until
something else is a fault, and it is enough that `sp` is below. Without memory protection, it can be noticed in three ways:

- **The guard**, as soon as `sp` passes the end. Both cores get its interrupt, and the one whose guard
  didn't fire returns at once.
- **An interrupt** that comes with fewer than 128 bytes left, since its registers don't fit. The guard
  may then fire inside the interrupt, or when another thread is already running.
- **FreeRTOS**, at the next change of thread, if the lowest 16 bytes of the stack were written. The
  position is then where the program was at that moment.

Without memory protection, these still damage the kernel, or stop the computer:

- A write to memory that isn't the program's.
- An overflow by more than about 1 KB at once, as by a function with very large variables: the registers
  are saved outside the stack, so it is a kernel crash. So is a wrong number in `sp`, which may even
  fail again without end.
- An access that the cache refuses, and interrupts that the program itself masks.

### Stopping and pausing

A program shares core 0 with whoever stops or pauses it, so at that moment it isn't running: an
interrupt has saved its registers. That is why a program stuck in a loop can be stopped
too.

| Where the program is | [`code_stop`](platform.md#code_stop) | [`code_pause`](platform.md#code_pause) |
|---|---|---|
| in its own instructions | changes the saved place, so that the thread goes on in `leave_program_stopped` (`gate.S`), which returns to `code_run` | FreeRTOS suspends the thread |
| in a call to the kernel | wakes the thread; at the end of the call the gate leaves | at the end of the call the gate suspends its own thread |
| not started yet | `program_call` (`gate.S`) returns at once | `program_call` suspends its own thread |

- The gate and `program_call` look for a stop or a pause with interrupts masked, in the same step that
  enters the program, so none is missed.
- A thread that waits for ever in `thread_sleep` also looks suspended to FreeRTOS. `suspended`, in the
  thread's struct, says which ones a pause suspended: only those are resumed.
- [`thread_position`](platform.md#thread_position) finds the place in the same saved registers. In a call
  it is the address that the call returns to, which the gate keeps at the top of the kernel's stack, less 2:
  inside the instruction that called.
- `code_stop`, `code_pause`, `code_resume`, `code_interrupt` and `thread_position` called on core 1 are a kernel crash, since the program may be
  running at that moment. So is a second thread from `thread_create` that runs the same `Code`: it would use the same
  kernel's stack.
- A stopped program leaves when its thread gets its turn, which never comes while a thread of higher
  priority, such as that of a [more important program](process.md#settings), uses all of the processor's time.

### Interrupting a program

With memory protection, [`code_interrupt`](platform.md#code_interrupt) makes a thread run a function of its program and
then go on where it was. That may be between any two instructions, so all the registers that a function may change have to
come back. They wait in the program's own stack, in an `InterruptFrame` (`code.c`) of 192 bytes, right below the
program's `sp`, and the function's variables come below it.

| In the frame | Who writes it and puts it back |
|---|---|
| `ra`, `t0`-`t6`, `a0`-`a7`, `sp` and the next instruction | the kernel |
| the registers of the two hardware loops, which a program can't read | the kernel |
| `ft0`-`ft11`, `fa0`-`fa7`, `fcsr` | `program_interrupt` (`traps.S`), since the kernel may not have them: FreeRTOS saves them only when another thread wants them |

The others (`s0`-`s11`, `fs0`-`fs11`) every function keeps by itself.

1. **It begins** where the program is. In its own instructions: `code_interrupt` takes the registers from where an interrupt
   saved them. In a call: the gate does it when the call is over (`interrupt_after_call`), after it has looked for a stop and
   a pause. In a pause: `code_resume` does it.
2. **`program_interrupt`** is where the thread then goes on, in user mode, on the page of the gate. It keeps the
   floating-point registers, calls the function, puts them back, and does `ecall` with 2 in `a7`.
3. **The way back** is `end_interrupt`. If the function was asked for meanwhile, it runs again with the same frame.
   Otherwise the kernel puts everything back, and the program goes on.

- The frame is in memory that the program can write, and so is `sp`. The kernel only takes a frame that is whole inside the
  thread's part of the stack, and only if there was an interruption. Otherwise the program crashes with `invalid
  instruction`. What is in the frame isn't checked, since it only becomes the program's registers. The exception is a
  hardware loop outside the program's code, which is dropped: the processor would also follow it in the kernel.
- Without room for the frame, the program crashes with `stack overflow`.
- From `code_interrupt` until a call made by the function arrives, it takes 13 us, at most 15.

### What is protected

The kernel's code and constants can't be written, on both cores, not even by the kernel: that is a memory
fault. The rest of the PSRAM can be written and also run, since programs are loaded there.
`platform/nano/protection.c` sets this in place of IDF, which would let nothing run from the free PSRAM.
What programs can touch is in [Memory protection](#memory-protection).

## NVRAM

The driver `nvram` (`platform/nano/nvram.c`) keeps the values of [`nvram.h`](drivers.md#nvramh)
in the flash partition `nvs`, with IDF's library NVS. They stay after a reset, a power cut, and
`make nano-flash`.

- **Room.** 53 values of 1000 bytes fit. Each takes 32 bytes for every 32 or part of them, and
  64 more.
- **Time.** Of 200 changes of 1000 bytes, the average took about 25 ms, reading back included, and
  the slowest 69 ms: now and then NVS must first free a part of the flash.
- **An NVRAM that can't be read**, such as one written by a newer version of NVS. The driver starts,
  but without a device, so modules find no NVRAM. The log says why, and nothing in the flash
  changes:

```
0.007 nvram: ERROR: cannot be used: ESP_ERR_NVS_NEW_VERSION_FOUND; "do nvram erase" empties it
```

- **`do nvram erase`** forgets all values, at any time, and there is no way back. The device is
  removed, and comes back empty. The key of [`/settings/secrets`](settings.md#the-secrets) is one of them.

The board's tests use this same partition, with names that begin with `test-`, and remove them.

## Graphics

The driver `graphics` gives a picture on the VGA monitor, through
[`graphics.h`](drivers.md#graphicsh). `platform/nano/video.c` makes the signal, with IDF's driver of
the RGB panel, and `platform/nano/graphics.c` is the driver, with the modes, the pictures and the
copies.

| Mode | Lines, frames | Pixel clock |
|---|---|---|
| 960x540 | 33.75 kHz, 60.05 Hz: half of the timing of 1920x1080 | 37.125 MHz, from the APLL |
| 800x600 | 37.88 kHz, 60.32 Hz: VESA's | 40 MHz, from the 160 MHz |

Both have 256 colors, a framebuffer, one or two pictures, a palette that changes and a
[text mode](drivers.md#graphicsh), in which [kshell](../user/kshell.md#screen) shows. There is no
`graphics_fill` and no game rectangle yet. The signal begins with the first
mode, which kshell sets at the start: a black picture.

- **The picture** is in the PSRAM, one byte per pixel. Its colors have 12 bits, 4 for each of red, green
  and blue, one pin for each bit. An interrupt looks the colors up, 10 lines at a time, into two
  buffers in the internal memory (38 KB at 960x540, 32 at 800x600), which the DMA sends in turns. A new
  palette or picture shows from the next frame on; several changes within one frame add up.
- **The memory** of a picture is taken once, when a mode first has it, for the larger size: an area of 512 KB for
  each. The palette, 512 bytes, is there from the driver's first start. None of them is moved or freed, also
  when the driver restarts, so programs can map them. The interrupt copies the palette into the internal memory at
  the start of each frame, which takes no time that can be measured.
- **The text mode** has no picture in memory. The same interrupt makes each line from the grid of
  characters and a copy of the font (`platform/nano/text-lines.c`), both in the internal memory: 25 KB, taken from
  the start. The framebuffer stays as it was, and changes of the picture or the palette show once the text mode
  is closed. The cursor is lit for 30 frames and then off for 30, from when it was placed. The grid begins at
  an even pixel, so at 960x540 the border has 8 pixels on the left and 7 on the right, where the emulator
  has 7 and 8. A change of the text shows at once, perhaps only half of it for one frame.
- **Core 1** has that interrupt, and nothing else of the kernel's. Each 10 lines take up to about
  three quarters of their time, and up to 92% while copies run without a pause; text takes less. The events come from
  the driver's thread, on core 0. A frame's event is left out if a change came too late for that
  frame: the event of the next one says that it shows.
- **Copies** are made by the processor, in the driver's thread: 8 KB, then a rest of a millisecond
  or two, so the whole screen takes about 130 ms. At full speed they would take the PSRAM from the
  video, and the picture may shift. For the same reason, a mode of the same size, with one picture more or
  less, clears them slowly, in about 130 ms each, while they show. Another size stops the signal and clears them
  at full speed.
- **What the monitor accepts** comes from its description, the EDID, read over the [I2C bus](#the-i2c-bus)
  each time that the modes are asked for. 960x540 is accepted by a monitor that prefers a 16:9 size and
  whose limits include its two frequencies. Without a monitor, or with one that doesn't say, it is
  `MONITOR_UNKNOWN`. 800x600 is never refused, since something has to be shown. The log has the preferred size
  and the two answers, the first time and when they change. A monitor changed later keeps the mode.
- **A picture out of its place.** When an interrupt is lost, the picture stays shifted. The driver sees
  that the first lines after a frame's start aren't the usual ones, and starts the signal again, at most once a
  second. The log says so the first time, and `video_restarts` counts them.
- **If the video doesn't start or stops**, `graphics_set_mode` answers `ERROR_NO_ANSWER`, or
  `ERROR_NO_MEMORY` if the internal memory isn't enough for the two buffers. The old mode is then gone too, and the
  driver asks for its restart.
- **After a kernel crash** no interrupt comes to make the lines. So the
  [crash calls](drivers.md#crash-calls-of-the-text-mode) draw the characters in the framebuffer, whose pixels
  are lost, and start the signal again with the registers only (`platform/nano/video-crash.c`). From then on the DMA
  sends the framebuffer again and again, without the processor. It has one byte per pixel, `00RRGGBB`: the 16 colors
  of the text need only 2 bits for each of red, green and blue, and each bit goes to two pins. The cursor
  is a steady block. If no mode was set, or the crash came while the mode was being changed, there is no signal, and
  `crash_open_text` answers `ERROR_GONE`. If the hardware doesn't start again, the cable says which register.
  For the DMA the framebuffer begins at a multiple of 128.
- **The supply** of two color pins, GPIO 47 and 48, is the card's, LDO 4. Both drivers take it and neither gives it
  back. When the driver stops, all 14 pins stay at 0 V.

`show graphics` has the values, since the mode was set except the last one:

| Value | |
|---|---|
| `width`, `height` | of the picture; 0 if no mode was set |
| `text` | whether the text mode is open |
| `frames`, `lost_frames` | whole ones, and those without some of their lines |
| `late_buffers` | times that 10 lines weren't ready when their turn came: the monitor showed older ones |
| `slowest_buffer` | the most that 10 lines took, in % of their time |
| `video_restarts` | pictures out of place, since the driver started |

`do graphics test_picture 960`, or `800`, sets that mode and shows a picture to look at
(`platform/nano/test-picture.c`), until the next mode: a border of 1 pixel, which must be complete; ramps of
red, green, blue and gray; lines of 1 pixel, upright and flat, which must be even; and a circle, which
must be round. Its colors stay in the palette, also in the next mode. The module isn't told that what it drew is
gone. The action ends the text mode too, so an open
kshell leaves the monitor, says so in the terminal, and shows there again once it is closed and opened.

The tests `graphics-nano`, `graphics-nano:text-960` and `graphics-nano:text-800` read the signal back on the
same pins, so they need no monitor.
`text-lines` compares the lines of text with the emulator's, pixel by pixel.

## USB

The driver `usb` has the USB-A port, with Espressif's libraries `usb` and `usb_host_hid`. It finds
keyboards and mice, also behind a hub. Two drivers on top of it make them devices of the kernel:
`usb_keyboard` ([`keyboard.h`](drivers.md#keyboardh)) and `usb_mouse` ([`mouse.h`](drivers.md#mouseh)).

- **What it takes.** The interfaces that declare themselves a keyboard or a mouse (HID, boot
  subclass). A device that is both counts as two. Anything else is ignored, with a line in the log.
- **Keyboards** use the boot protocol, the same 8 bytes on all of them, and send only when a key
  changes. **Mice** use their own, whose description the driver asks for.
- **Speed.** The whole port runs at 12 Mbit/s: the library can't use keyboards and mice behind a faster
  hub. It keeps clearing the bit of the chip that says so, and a timer looks every 10 ms.
- **Start.** It doesn't wait for the devices, which come about a second later:

```
0.735 usb: added Logitech Mechanical keyboard (keyboard)
0.735 drivers: usb_keyboard: added Logitech Mechanical keyboard
0.980 usb: added HP USB Optical Mouse (mouse)
0.980 drivers: usb_mouse: added HP USB Optical Mouse
```

`show usb` has the number of devices, with the hubs (`usb_devices`), how often the speed's bit was lost
(`speed_bit_lost`), and for each keyboard and mouse its name, kind, reports and failed transfers. The
list `devices` is empty, as in every driver that others use: they are in `usb_keyboard` and `usb_mouse`.

### Its threads

All are on core 0, where the library's interrupt is.

| Thread | Priority | |
|---|---|---|
| `usb-library` | normal | the library's own work, and the port's power (`platform/nano/usb-port.c`) |
| `usb-hid` | normal | the callbacks for reports, which send the events of keys and mice, and for keyboards and mice that come and go |
| `usb` | high | opens and closes them, makes every request (`platform/nano/usb.c`), and adds and removes the devices of the two drivers above |

`usb-hid` also ends each request, so a callback that made one would wait for itself: callbacks only leave
work for `usb`. An interface stays open until its device is unplugged, since the library can't open it
again after closing it. A restart of `usb_keyboard` or `usb_mouse` only stops and starts its reports.

The two drivers start and stop inside the thread `usb` too (`usb_do`), so nothing is added or removed by
two threads at once. Setting a keyboard's lights is also work for `usb`: the caller waits at most 6 s, and
then gets `ERROR_NO_ANSWER`. If the keyboard leaves meanwhile, it gets `ERROR_GONE`.

### Faults

After a failed transfer a keyboard or mouse sends nothing more. An unplugging begins in the same way, so
`usb` waits 1 s. If the device is still there, its driver asks for a [restart](drivers.md#restarts): first
`usb_keyboard` or `usb_mouse` alone, and if it happens again within 60 s, `usb`, where all USB devices go
and come back.

### Stopping

A stop switches the port off, so all devices leave as if unplugged, and removes the library. It takes
about 120 ms, and up to 1.3 s if the library was still finding devices, because it waits for that. After
a restart by hand everything is back in about a second. If a stop doesn't end in 3 s, the log says at
which step, and the driver stays failed until the computer restarts.

The tests `usb` and `usb-input` pass with nothing plugged in. From a script, `usb-input` takes other
arguments: `watch` prints for 30 s what the mice and keyboards do, and `fault` makes up two failed
transfers of a keyboard.

IDF's own lines in the log, such as `EP command error` when a device leaves and `Transaction Translator
has not been implemented yet` when a hub comes, are normal.

The library ends some of its errors in a kernel crash. One is known: a hub pulled out at the moment when
a device behind it is being added.

The test `usb` restarts it 3 times, and stops it 6 times while it finds the devices. It also passes with
nothing plugged in. More rounds, which take a minute and a half and need a keyboard and a mouse on the
port, are for a script in `scripts/`, after `make nano-test TESTS=usb`:

```python
from pc_link import board_tests

with board_tests.start_board("/dev/ttyACM0") as board:
    board_tests.send_test(board, "usb:20")
    board_tests.start_test(board, "usb:20", seconds=150)
```

## The microSD card

The driver `sd` (`platform/nano/sd.c`) has the card in the Nano's slot, through
[`disk.h`](drivers.md#diskh), on 4 lines at 40 MHz. The module [fs](fs.md) mounts it.

- **In and out.** The slot has no line that tells of a card, so the driver is asked by
  [`check`](drivers.md#check). A card that stops answering is switched off and on. If one answers
  then, the driver is restarted; otherwise the device is removed.
- **Which cards.** Cards from before SD 2.0, of up to 2 GB, aren't found. A card that fails to start
  3 times is left alone until it is taken out.
- **Errors.** A transfer spoiled on the wires is tried 3 times. If the card answers but the transfer
  keeps failing, it is `ERROR_DISK_DAMAGED`.
- **The C6** is on the other slot of the same SDMMC controller, which is created once and never
  deleted.

`show sd` has `sectors` and `clock_khz`, both 0 without a card.

### Crash calls

`crash_disk_describe`, `crash_disk_read` and `crash_disk_write` (`platform/nano/sd-crash.c`) use only
the registers: no interrupts, locks, memory or IDF driver. The first call resets the controller and
starts the card again, at 20 MHz, so afterwards neither the C6 nor the normal calls work. The data moves through the
controller's DMA, at most 8 sectors at a time: on this chip the CPU can't empty the FIFO itself.
They need the driver to be running, and give `ERROR_GONE` if it isn't.

Each `crash_disk_describe` starts the card again, since it may have been swapped. It says the same as
`disk_describe` of the same card. An empty slot can't be told from a card that doesn't answer: both
are `ERROR_NO_ANSWER`.

The test `sd` needs a card with a partition table. It writes only to 8 sectors just before the first
partition, and puts back what was there. It also reads the card while `c6` restarts.

To try [`format`](format.md) after a kernel crash, which erases the card, add this line to
`test/tests.txt` for a moment, and run `make nano-test TESTS=crash:card`:

```
crash:card  test/nano/crash.c  by-name expects=memory fault at 0x8 keys=format -y sd => sd is formatted
```

## The C6

The ESP32-C6 is a second chip on the board, with the radio: Wi-Fi and Bluetooth LE. The driver `c6`
(`platform/nano/c6.c`) has the link to it, over SDIO, with Espressif's library `esp_hosted`.
[Bluetooth](#bluetooth) and [Wi-Fi](#wi-fi) use it.

- **Firmware.** The C6 must run `esp_hosted` 3.1.0, the same version as the library here. With another
  one there is no radio: the driver works, but its `link` is `wrong firmware`, and the log says to run
  `bringup/c6-update`. The OS never updates it.
  It is our own build of Espressif's firmware (`bringup/c6-firmware`), which doesn't divide the radio's
  time between Wi-Fi and Bluetooth, so that the Wi-Fi stays fast with a Bluetooth keyboard. Espressif's
  has the same version, so the version doesn't tell them apart. With ours, Bluetooth must never listen all
  the time, or the Wi-Fi's connection falls: a search listens for 30 ms of every 300.
- **Start.** It doesn't hold up the computer: a thread, `c6`, resets the C6 and connects, which takes
  1.9 s. A driver above asks [`c6_ready`](../../platform/nano/c6.h).
- **Memory.** The link takes 87 KB of internal memory. After a stop 5 KB of them stay in use, once.

```
0.020 drivers: c6: started (0 ms)
1.877 c6: ready, firmware 3.1.0 (1856 ms)
```

`show c6` has:

| Value | |
|---|---|
| `link` | `stopped`, `connecting`, `ready`, `wrong firmware` or `stuck` |
| `firmware` | the C6's, or `older than 1.0.0`, which can't tell more |
| `connect_ms` | how long the last connection took |

### When it fails

- **A stop** of a link that works takes 11 ms. While it is connecting, the stop first waits for the
  library, which can't be interrupted: normally up to 1.9 s, and about 20 s at the very most, if the C6
  falls silent in the middle.
- **A link that breaks** is restarted, when the library notices. It may not while nothing is sent.
- **A C6 that restarts by itself** has forgotten all that was asked of it, so the driver restarts too.
- **A C6 that doesn't answer at the start** is given up after 3.4 s. The library can't be stopped then: its
  thread `sdio_write` waits for the C6's first message and never looks whether it should end. The driver
  waits 5 s for it, sets `link` to `stuck` and stays failed until the computer restarts. The rest goes on.

```
3.434 c6: ERROR: no connection after 3425 ms: I/O error
8.439 c6: ERROR: stopping didn't end; only a restart of the computer helps
```

IDF's own lines `Reset co-processor using GPIO[54]` and `conflict found for GPIO[54]`, at each start, are
normal.

The test `c6` restarts it twice, and once while it connects. With other arguments, from a script as in
[USB](#stopping): `20` for that many times, `fault` for a C6 that never answers, and `dead` for one that
falls silent once it is ready.

## Bluetooth

The driver `bt` (`platform/nano/bt.c`) is [`bluetooth.h`](drivers.md#bluetoothh) on the Nano, with
NimBLE, IDF's Bluetooth LE library. NimBLE runs on the P4, and the radio is in [the C6](#the-c6). It turns the
radio on and off, searches, pairs, and lets paired peers come back. On top of it is `bt_keyboard`
(`bt-keyboard.c`): each connected [keyboard](#bluetooth-keyboards) is an ordinary one of the kernel. A
connected mouse does nothing yet.

- **The device** `ESP32-C6 Bluetooth` appears when the C6 is ready, 1.9 s after the start, with the radio off.
  The module [bluetooth](bluetooth.md) then turns it on, unless its settings say no.
- **Radio on** takes about 0.1 s, in the background. A search asked for meanwhile begins, and its time
  counts, once the radio is on.
- **Searching.** The C6 listens for 30 ms of every 300, so that the Wi-Fi keeps its connection. A peer
  may take some seconds to be heard. Only those in pairing mode are reported: when first heard, when their
  name or kind becomes known, and then at most once a second. At most 64 are remembered; a new one takes the
  place of the one silent for longest.
- **Kind.** A peer that says it has keys or a pointer (HID), but not what it is, counts as a keyboard.
- **Pairing.** Only with a peer that a search has reported since the radio is on. A keyboard that can type the
  number gets one to type; the others pair without it. It takes at most 50 s, plus up to 6 for undoing it. The
  module hears of a failure only when nothing of it is left. Why it failed is in the log.
- **Coming back.** The peers of the list are waited for all the time, also listening for 30 ms of every 300. One
  counts as connected once the connection is encrypted with its keys. A connection that fails is tried again at once,
  and after the third time in a row after 1 s.
- **Limits.** 8 peers in the list, and 4 connected at once. With 4 connected nobody is waited for, and
  `bluetooth_pair` gives `ERROR_NO_MEMORY`.
- **Peers whose address changes with time.** The C6 recognizes only 5 of them, the first of the list. For each one more
  NimBLE writes `pvcy_add_entry failed` in the log. Peers whose address stays the same aren't affected.
- **A peer that has lost its key**, such as one that was paired with another computer since, isn't waited for again
  until the next `bluetooth_set_paired`. The log says that it must be paired again.
- **Memory.** The radio takes 35 KB of internal memory while it is on. With too little free, it starts but gets no answers from the C6.

```
1.866 c6: ready, firmware 3.1.0 (1857 ms)
1.866 drivers: bt: added ESP32-C6 Bluetooth
1.974 bt: radio on (105 ms)
```

`show bt` has:

| Value | |
|---|---|
| `radio` | `waiting for the C6`, `off`, `starting`, `on`, `stopping` or `stuck` |
| `doing` | what the radio does: `nothing`, `pairing`, `calling a paired peer`, `searching` or `waiting for paired peers` |
| `peers` | the paired ones: `name`, `connected`, and `signal` in dBm, read every 10 s |
| `heard` | the advertisements that came, of all peers |
| `lost` | those that came too fast |

`do bt disconnect` disconnects all paired peers, for tests. They come back by themselves.

### Bluetooth keyboards

When a paired peer has connected, the thread `bt-hid` (`bt-hid.c`) asks it what it is, each time again:

1. a larger size for messages;
2. its HID service, with the number and type of each report;
3. the description of its reports, of at most 1024 bytes. It says whether the peer is a keyboard, a mouse or both, and
   not the name or the kind that the peer gives when it is searched for;
4. to send the reports that have its keys or movement. Those before that are lost.

Then `bt_keyboard` adds the device, with the peer's name. The log says `"NAME" is a keyboard, read in N ms`, and
`bt_keyboard: added NAME`. An RK302 takes 0.9 to 1.5 s each time, and what is typed on
it before that is lost.

- **Keys.** The reports go from NimBLE's thread straight to `bt_keyboard`, not through the queue of `bt`, so a search that
  hears many peers doesn't delay them. Only the report with the ordinary keys is used: media keys do nothing.
- **Lights.** `keyboard_set_lights` waits at most 6 s for `bt-hid`, then it is `ERROR_NO_ANSWER`. A keyboard without
  lights, or that refuses them, is `ERROR_NOT_SUPPORTED`, and one that went meanwhile `ERROR_GONE`.
- **While one is read,** which is many requests, the lights of the others are set between two of them, and those that
  went are removed. But a request that gets no answer holds this up for as long as NimBLE waits, 30 s. Keys aren't held up.
- **Something else,** such as a watch: the log says once that it `is no keyboard or mouse`, and it stays connected.
- **One that can't be read** is disconnected, and comes back by itself. After the third time in a row it is left alone until
  the next `bluetooth_set_paired`, and the log says so.
- **A restart of `bt_keyboard`** doesn't disconnect anything, and the keyboards aren't read again. A restart of `bt` or `c6`
  disconnects all.
- **The battery** isn't read.

### One thing at a time

NimBLE can't search and connect at once, so the radio does only one of these, the first that is wanted:

1. a pairing;
2. a search. If it hears a paired peer that is away, it pauses for at most 5 s to connect to that one;
3. waiting for the paired peers that aren't connected.

The time of a search goes on while something else is done. One function decides, `follow_radio` in `bt.c`. It ends
what the radio does and waits for NimBLE's event about that before it begins the next.

### The keys of the paired peers

Only the module keeps them. NimBLE has a copy in memory, which is made to match the list after each
`bluetooth_set_paired` and each time the radio goes on. That happens while the radio does nothing else, since NimBLE
ends a search or a wait to give the C6 a key.

`keys` in `BluetoothPairing` is one byte for the format, 1, and then NimBLE's two structs of the peer: its keys and
ours. Ours are empty if the peer asked for none, as the RK302. Keys of another size or format, or without the
peer's long-term key, are refused with a line in the log, and the peer must be paired again.

### The threads of Bluetooth

| Thread | What it does |
|---|---|
| `nimble_host` | NimBLE's own. It puts what it heard into a queue of 64 (`bt-nimble.c`, `bt-link.c`), and sends the events of the keys |
| `bt` | takes from the queue, calls NimBLE, and sends all the events of `bluetooth.h` |
| `bt-hid` | asks the connected peers what they are, sets the lights, and adds and removes the keyboards. Its requests to NimBLE are in `bt-gatt.c` |
| `bt-stop` | only while NimBLE stops, which could wait for ever |

The module's calls only say what is wanted and wake `bt`, so they never wait for the C6. The lock of the
driver is held during an event, but never while NimBLE is called.

### When Bluetooth fails

- **NimBLE loses the C6**, or isn't ready 10 s after it began: the driver restarts.
- **The C6 falls silent:** turning the radio off then takes about 5 s. A restart of `c6` brings all back.
- **NimBLE doesn't stop** within 5 s: `radio` is `stuck`, and the driver stays failed until the computer
  restarts.

The test `bt` passes with nothing around. With other arguments, from a script as in [USB](#stopping): `watch`
prints for 30 s what a search finds, and `dead` holds the C6 in reset during a search.

The test `bt-pair` waits for invented peers, which never come. With `keyboard` it says, step by step, what to do with
a real Bluetooth keyboard, and with `number` the same for one that can type the number. On the PC,
`test/pc/bt-radio.c` tests all but NimBLE, with an invented radio.

The test `bt-keyboard` restarts the three drivers without any keyboard. With `type` it says, step by step, what to type on
a real one. The cable shows nothing while kshell is open, not even the end: `scripts/pc-link.py --nano kshell log` shows
the steps. On the PC, `test/pc/bt-keyboard.c` tests `bt-hid.c` and `bt-keyboard.c` with invented peers.

## Wi-Fi

The driver `wifi` (`platform/nano/wifi.c`) is [`wifi.h`](drivers.md#wifih) on the Nano, with the radio of
[the C6](#the-c6). It searches, joins and leaves. The addresses, and all that goes through the network, are
of [the driver `network`](#network), which gets the interface from here.

- **The device** `ESP32-C6 Wi-Fi` appears when the C6 is ready, 2.1 s after the start, with the radio off. With
  the [wrong firmware](#the-c6) in the C6 it never does.
- **Security.** Networks without a password, and WPA2 or newer with one. WEP and the first WPA are refused.
- **Joining** takes 2.9 s, and the address comes 1 s later. The strongest access point with the name is used.
  A wrong password is told after 8.7 s, one under 8 characters at once, and a name that isn't there after 2.5 s.
- **Errors.** `ERROR_WIFI_WRONG_PASSWORD` is what the C6 says of a password that isn't accepted, which can
  also be a signal that is too weak. All else is `ERROR_WIFI_NOT_IN_RANGE`, also security that is refused and
  no answer in 29 s. The log has the C6's reason, a number of IDF's `wifi_err_reason_t`.
- **Searching.** The C6 looks at all channels again and again, about 2 s each time, and what it found comes
  together at the end of each. A search ends in time, but never before the first of these. It goes on while a
  network is joined, but waits while one is being joined. Networks that hide their name aren't reported.
- **Leaving** breaks the open connections, within some hundredths of a second.
- **The password** stays only in memory, here and in the C6, and never goes to the log. The network's name does.
- **Memory.** 8 KB of internal memory besides the C6's link. Joining takes none.

```
2.223 drivers: wifi: added ESP32-C6 Wi-Fi
2.315 wifi: radio on
5.130 wifi: joined Hearts
```

`show wifi` has:

| Value | |
|---|---|
| `on` | the radio is wanted on |
| `joined` | the network's name, or nothing |
| `searching` | a search is going on |
| `signal` | in dBm, the last time that the module asked for it |
| `channel` | of the network, 0 in none |

**When the C6 falls silent**, the first request that gets no answer, after 5 s, restarts `c6`, and with it
`wifi` and `bt`. The device then comes back with the radio off.

The driver's thread, `wifi`, makes all requests to the C6 but the one for the signal, so no other call waits for it.

### The test's network

The tests `wifi`, `wifi:join`, `wifi:use` and `wifi:restart` need a real network: its name in the first line of
`bringup/wifi/network.txt` and its password in the second. Git ignores that file. `make nano-tests` puts it in
the test, never in the kernel. Without it the tests only say `SKIPPED` in the log, and pass. The internet is
used if it is there. From a script as in [USB](#stopping), `wifi:dead` holds the C6 in reset while joined.
[`make nano-speed`](#the-networks-speed) uses the same network, and fails without the file.

`net:use`, `net:many` and `net:restart` (`test/nano/net.c`) join it through [`/net/wifi/known`](net.md#wi-fi), as a program
does. They have no card, so the networks that the board knows aren't touched. `net:password` has the access point refuse
a password 3 times. It takes 28 s, too near the limit of a test, so it is only for a script too.

## Network

The driver `network` offers names, TCP, UDP and ping through [`network.h`](drivers.md#networkh), over
lwIP, the TCP/IP software that comes with IDF. [Wi-Fi](#wi-fi) connects it. There is no driver for Ethernet
yet, so that interface is never connected. Without a network only `127.0.0.1` can be reached, the Nano
itself, and any other address is `ERROR_NETWORK_UNREACHABLE`. An IPv6 address, and the name of an address (`network_find_name`), are
`ERROR_NOT_SUPPORTED`.

- **Who sends the events.** lwIP's own thread, `tcpip`, which has a higher priority than all of the
  kernel's. What an event function does there holds up the whole network.
- **Two locks**, always in this order: lwIP's, then the driver's. A call takes both, and lwIP holds its
  own whenever it calls the driver. Both are held during an event.
- **It starts once.** lwIP can't be stopped, so a restart of the driver only closes all connections, with
  a reset for the other side.

| Limit | |
|---|---|
| Connections, servers, UDP ports and pings | 32 in all |
| Visitors waiting to be accepted | 16 for each server, not counted in the 32 |
| TCP, to send | 41,760 bytes for each connection, copied by `network_send` |
| TCP, received and not yet read | 65,535 bytes for each connection; then the other side has to wait |
| UDP, received and not yet read | 32 messages and 64 KB for each port; the rest is thrown away and counted |
| Searches for a name | 4 at once, each with at most 8 addresses |
| One ping | 1472 bytes of data |
| One UDP message | 65,507 bytes. From another computer only up to 1472: lwIP throws away those that come in pieces |

- **Memory.** The data is in the PSRAM. The start takes 10 KB of internal memory, once.
- **Data that isn't read** waits in the PSRAM too. Over Wi-Fi each packet arrives in the internal memory, which the
  C6's link needs, and is copied out of it (`CONFIG_LWIP_L2_TO_L3_COPY`).
- **Speed.** On `127.0.0.1`, 1 MB each way at the same time takes 0.25 s. Over Wi-Fi, near the access point, about
  4 MB/s from the Nano and 5 to it, or 2 and 3 at the same time. A ping to it takes 3.5 ms, and 7.5 while it sends.
  Programs, [through `/net`](net.md#on-the-nano), get a little less.
- **An old connection** stays in lwIP for 2 minutes after its end, 200 bytes, at most 64 with the open
  ones. A new one takes the place of the oldest if needed, or of one between the same two ports.

`show network` has:

| Value | |
|---|---|
| `connections` | as [the emulator's](emulator.md#network), but `port` is always the real one, 0 for a ping |
| `messages_lost` | UDP messages thrown away since the start, because nobody read those before them |

Other differences from the emulator:

- Ports below 1024 are ordinary ports: nothing is added to them.
- lwIP lets a connection have the port of a server (`from` in `network_connect`), and a server at one
  address the port of another at any address.
- When an interface's address changes with none in between, a server or UDP port that was opened at the
  old one goes to the new one, but `network_local_address` still gives the old one.
- `network_send_to` answers `ERROR_NO_MEMORY` when the message can't be sent for lack of memory, never
  `ERROR_NETWORK_TRY_LATER`.

### Names on the Nano

- `localhost`, and an address written as a name, are answered always. Any other name is
  `ERROR_NETWORK_UNREACHABLE` at once while no interface is connected.
- lwIP doesn't say why it found nothing. With a connection and a name server it is
  `ERROR_NETWORK_NOT_FOUND`, also when the server doesn't answer, which takes some seconds.
- A search that was given up still takes one of the 4 places, until lwIP ends it.

### Ping on the Nano

An answer "can't be reached" from a computer on the way is `ERROR_NETWORK_UNREACHABLE`. When the
interface goes down, a ping on its way gets no event: whoever sent it gives it up. Pinging a whole
network (a broadcast address) is `ERROR_BAD_REQUEST`.

### Interfaces on the Nano

There are always two, `ethernet` and `wifi`. Each one's own driver makes it, and gives it to `network`
with `network_interface_set` (`platform/nano/network.h`), or takes it away with NULL before it destroys
it. That driver connects it; the addresses are `network`'s.

- The addresses of an automatic one are zeros until the network gives them, and while it is
  disconnected. A fixed one always shows those that it was given.
- **The computer's name** (`network_set_name`) goes with each question for an address, and has at most 32 letters. It is
  given to an interface as soon as that exists. Without one the router hears IDF's, `espressif`.
- **Fixed addresses** (`network_set_interface`) are remembered until the driver stops, also while the
  interface is disconnected or doesn't exist, and applied each time it comes back. The call returns before
  they are applied; the event `interfaces_changed` comes after. One change may bring several of these events.
- **With both connected, Ethernet is used**, with its name servers. Connections that are open stay on
  their own interface.
- **A connection breaks at once when its interface goes down or gets another address**, with
  `ERROR_NETWORK_CONNECTION_LOST`, or `ERROR_NETWORK_UNREACHABLE` if it wasn't open yet.
- **IDF's name servers.** IDF forgets those in use when any interface changes its addresses, so
  `network-interfaces.c` puts them back after each change.

The tests `network` and `network-names` are the same on both. `test/pc/network.c` and
`test/pc/network-names.c` have what needs Linux on the other side, and `test/nano/interfaces.c` what
needs interfaces: it makes two that throw away all that is sent.

## Differences from the PC

- **Threads.** All of the kernel's run on core 0; core 1 is for the video. A thread of
  higher priority always runs first, and equal ones take turns. In FreeRTOS the three of programs are 1, 2
  and 3, and those of the kernel 4, 8 and 12, below IDF's own tasks.
- **Memory.** `mem_alloc` and the threads' stacks use the 32 MB of PSRAM. The program itself
  is copied there too, so a little less is free. The internal memory is left for what needs
  it. Global variables are there too, except those that `platform/nano/linker.lf` puts in the PSRAM: the
  output of a kshell command, 128 KB.
- **Stacks** have the size asked for, not more.
- **An ended thread** keeps its memory until the next `thread_create`, or until `mem_alloc`
  runs out.
- **Registers** are refused by [`mem_accessible`](platform.md#mem_accessible), since reading one
  can change it. Of the rest it knows the internal memory, the PSRAM and what is mapped of the
  flash, which is only for reading.
- **A division by zero** isn't a fault: it gives a number, -1 for integers.
- **Misuse of an `IrqLock`** isn't noticed: run the code on the PC first.

## Turning off

The board can't cut its own power. After an [`off`](system.md#devpower) everything is saved, all threads are frozen, and the
monitor shows, in the video mode that was set:

```
You can turn off the power now.
To start again, press the reset button.
```

- The video goes on by itself, as after a [crash](#crashes). Nothing else runs: no key, nor the button BOOT, does anything.
- The reset button, `scripts/pc-link.py --nano reset` or the power starts the board again.
- Without a screen only the log says it: `kernel: off: the power can be turned off now`.
- `scripts/pc-link.py --nano kshell off` gets no answer, and ends with an error.

## Crashes

What goes wrong in a program [ends only the program](#a-program-that-crashes). Whatever goes wrong in
the kernel is a kernel crash: a call of `kernel_crash`, a memory
fault, an invalid instruction, a stack that ran out, the misuse of a `Lock`, an `abort` or a
failed `assert` of IDF, and interrupts blocked for 0.8 s. Both cores stop. The report goes over the cable. Then
the reason shows on the monitor, by [`kshell_show_crash`](kernel-kshell.md#after-a-kernel-crash), in the
video mode that was set. The cable ends with `press a key for kshell`, and then the board is silent. Any key sent over the cable, for example
in `make nano-kshell`, opens [kshell](../user/kshell.md#after-a-kernel-crash) there. A reset (the
button, or `make nano-log`) starts the board again, as does kshell's `restart`.

The report is written on the stack of the thread that crashed. When that one has run out, it goes on
into 2 KB below it, which every thread has only for this: they aren't in the size that kshell shows. A
function with more local variables than that can still damage the free memory.

Kshell then runs in the thread and on the core that crashed, but on a stack of its own of 16 KB,
since the thread's may have run out. It gets there with `mret`, which ends the processor's handling of the first
fault: inside it, a second fault stops the processor for good without a word. The monitor's text is written on that stack
too. If this crashes, the
cable says `the screen crashed too`, with another report, and kshell then opens only over the cable. If kshell
crashes too, it says so, and only a reset helps.

A crash at the start of the system, before kshell sets the first video mode, shows only on the cable.

```
0.812 kernel: CRASH: memory fault at 0x8
thread test, program 18118341a, called from:
 0x48012d34 0x48012fad 0x480094c1 0x48009eb3 0x4801c51f
0x48012d34: write_to_8 at test/nano/crash.c:16
0x48012fad: test_crash at test/nano/crash.c:135
...
Core  0 register dump:
MEPC    : 0x48012d34  RA      : 0x48012fae  SP      : 0x48034950 ...
```

The board sends only the addresses, the latest first. `make nano-log` and `make nano-test`
add the names, if the program with that number is still in `build/nano`. When the kernel
itself called `kernel_crash`, the first ones are the crash code, and there are no registers.

Of the registers, `MEPC` is the instruction that failed and `MTVAL` the address it wanted.
The thread is `?` if FreeRTOS hadn't started yet.

A crash while a line was being logged starts in the middle of that line.

## Tests

```sh
make nano-test                     # all those of the board
make nano-test TESTS="lock code"   # those whose names start with "lock" or "code"
make nano-test TESTS="user/"       # only the user tests
make test-all                      # all those of the board, and the PC's at the same time
```

With names, those that the board runs [only by name](#which-tests-the-board-runs) run too.

The first three are `scripts/pc-link.py --nano test` ([PC tool](../user/pc-link.md#test)), in the
Python of ESP-IDF, which can flash.

The tests are not in the kernel: the board has the daily one, which is flashed only if it has another. The PC sends each
test over the [PC link](#the-pc-link) and asks for it to run, [as in the emulator](emulator.md#how-a-test-runs), with
these differences:

- `make nano-tests` compiles each test to one object, `build/nano/test-objects/test/platform/lock.o`, with the kernel's own
  options. The programs of `test/programs/` that a test uses are inside it: those whose names are texts in its file.
- The kernel takes memory in the PSRAM and says where. The PC then links the test for that address, in a few hundredths of
  a second, with the addresses of the kernel's functions (`scripts/pc_link/nano_link.py`, `test/nano/test.ld`). So the
  kernel only makes the memory runnable and jumps to its start.
- A test is refused unless the hash of `two-of-hearts.elf` is that of the kernel on the board.
- All of our own functions are in the kernel, also those that nothing there calls (`platform/nano/keep.lf`), which takes
  24 KB of flash. What a test uses of the C library or of IDF and the kernel doesn't have goes into the test,
  or into the kernel if it shares variables with what is there (`platform/nano/main/CMakeLists.txt`).
- The code, constants and variables of a test are together in the PSRAM and may all be written. A test of protected
  memory uses the kernel's own, and one that needs a variable in the internal memory takes it with `heap_caps_malloc`.
- Its memory stays taken until the next restart, since threads and lists of the kernel may still use it.
- The daily `/rom` is there, not the one that the emulator's tests have.

Every test finds the board after an [empty start](emulator.md#how-a-test-runs), alone or after other tests. An empty start
from another one takes half a second. The board remembers that it was asked for one in memory that only a restart by
software keeps. After a crash the PC asks for it with `restart empty` in kshell. The board is reset only at the start,
before a test with the mark `reset`, and after one that gives no result within 30 seconds or leaves the board without an
answer; a normal start comes first then, and it takes about 4 seconds in all.

A test of a driver starts only the drivers that it needs, such as only the clock's. Stopping all of them may
wait up to 1.9 s for the C6, which is still connecting ([When it fails](#when-it-fails)).

For each failed test, what the board wrote is shown.

After the kernel's tests come the [user tests](pc-tool.md#user-tests), `test/user/`, all in one normal start, which a reset
begins. After a crash the board is reset, and the next one goes on. They take about 7 seconds, reset included.

All the tests together should take at most 5 minutes, restarts included, building and flashing not. Passing that
is no failure: the other tests still run, and the run ends with how long it took and by how much that
is over the limit:

```
all 80 passed, 325 s
over the limit: the board's tests took 325 s, 25 s more than 300 s
the slowest: user/sh:stack 14.2 s, graphics-nano 13.1 s, ...
```

The second line names the 10 slowest, each test of `test/user/` by itself. The time of one includes the restart before it.

The limit of a single test, 30 seconds, does make it fail.

### Which tests the board runs

**Only those that are marked for it.** A test runs on the board if it checks something that depends on the board; the
emulator runs all that it can. The kernel's tests are listed in `test/tests.txt`, in the order they run, with their
marks:

```
json         test/kernel/json.c
lock         test/platform/lock.c    board
drivers      test/kernel/drivers.c   board fresh
```

- No mark: only in the emulator. The tests of `test/nano/` can't run there, so for them that is an error of the build.
- `board`: also on the board, in each run of all of them.
- `by-name`: also on the board, but only when `TESTS` has its name, or the start of it. For what is worth running when
  its code changes, and not every time.
- `by-hand`: compiled for the board, but neither `make nano-test` nor `make test-all` runs it, not even by its name. It
  has a command of its own, such as [`make nano-speed`](#the-networks-speed).
- `not-threads`, alone or before one of these: not for [`make test-threads`](emulator.md#tests). The board ignores it.

In `test/user/` the same is said by [`@on_board` and `@by_name`](pc-tool.md#user-tests) before a test. A file without
either doesn't run on the board.

After `board` or `by-name` may come how the test runs there:

- `fresh`: the board is restarted before it, if a test has run since the last start.
- `reset`: the board is reset before it, which also erases what a restart keeps, such as the time.
- `restarted`: the board is always restarted before it, so that the test sees what a restart keeps.
- `restarts`: the test restarts the board by itself, and fails if it doesn't. It is `fresh` too.
- `turns-off`: the test turns the board off. The log must say so, and then nothing may come for 3 seconds. It is `fresh`
  too, and the next test resets the board.
- `expects=TEXT | TEXT...`: it must end in a kernel crash. The first text is in the `CRASH`
  line, the others in what follows it, with the names of the functions, or in what came before it if
  they start with `before: `. The board must then
  stay silent for 1 second, or more: `silent for 5 s` as the last text.
- `keys=TEXT => ANSWER | TEXT => ANSWER...`, alone or after another mark: the PC waits for
  kshell's prompt, types each text and Enter, and the answer must come within 5 seconds. After a
  crash it first presses a key. Without `expects=`, the last answer is the test's result line, since
  the link is paused while kshell is open. Such a test is always `fresh`.

What follows a `:` in the name goes to the test as an argument: `crash:stack` runs the case
`stack` of `test/nano/crash.c`.

`test/platform/`, `test/kernel/` and `test/kshell/` are the PC's tests too, and each file of theirs must be
in the list. `test/nano/` is for what only the board has. A new test is a file with its own
`kernel_main`, as on the PC, and a line in the list, with `board` or `by-name` if the board should run it.

`python3 test/pc/pc-link.py --nano [PORT]` tests the PC link on the board. It isn't in the list,
since it needs the OS there, and not the tests: run `make nano-flash` first. It starts programs of
`build/nano/programs`, which `make nano-tests` compiles.

### The network's speed

```sh
make nano-speed                   # about a minute
make nano-speed ARGS=--damage     # tests the checker: one byte is changed
make nano-speed ARGS=--stalled    # the internal memory that unread data takes
make nano-speed ARGS=--net        # through /net, as a program
```

It measures [the driver `network`](#network) over Wi-Fi, against this PC, which must reach
[the test's network](#the-tests-network). `test/nano/network-speed.py` runs the test `network-speed` over the PC
link and exchanges data with it through `bringup/wifi/pc.py`, 10 s each way and then both, every byte checked. It
also sends 50 pings while the board is idle and 50 while it sends, and shows the free internal memory.

```
send, 10 s
  to PC     43.99 MB   4.40 MB/s  wrong bytes: 0
ping while sending: 7.6 ms on average, 16.9 the worst, 50 of 50 answered
internal RAM after send: 253007 bytes free, 214003 of them for DMA, 224360 at the lowest so far
```

It ends with `RESULT: ok` if no byte was wrong and no connection was lost, whatever the speed. One run says little:
the same program varied from 3.0 to 5.5 MB/s within an hour.

- `--net` runs the test `net-speed` in place of `network-speed`: the same data through the streams of [`/net`](net.md).
  To see what the module costs, run both several times, in turns.
- `--damage` must count one wrong byte, and so end with `RESULT: failed`.
- `--stalled` opens up to three connections that the test never reads, and fills each. The free internal memory must
  stay the same.

A test leaves what it created in the kernel behind, such as threads and parts, so it can't count on finding the
kernel as it started, unless it is `fresh`. Its own variables always start as they should.
