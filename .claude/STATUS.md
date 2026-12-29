# Status

Short on purpose: it is read at the start of every session. Add only what the next session needs.

## Where we are
- 2026-12-22: project started. The workflow is in place (carried over from Ace of Clubs).

- 2026-12-23: bring-up started: test firmwares in `bringup/`. Done: 2.1 (build, flash, log), 2.2a (the monitor recognizes 800x600 at 60 Hz from the sync lines), 2.2b (picture in RGB332, all 12 color lines right), 2.2c (12-bit palette, framebuffer in PSRAM) and 2.2d (widescreen: 960x540 from the APLL, with the palette; the OS may copy PSRAM at up to 9 MB/s there, 18 at 800x600). 2.2e: the 2D-DMA copies rectangles during the 960x540 video at up to 18 MB/s, in small pieces, and the PPA fills them. 2.2 is finished. 2.3 (microSD, alone and with video) is finished too: the code must run from PSRAM, not flash (DECISIONS). 2.4a: the ESP32-C6 answers over SDIO (Wi-Fi and Bluetooth LE), with a firmware older than 1.0.0. No OS code yet.

- 2026-12-24: 2.4b1 (the C6 runs `esp_hosted` 3.1.0, Wi-Fi and Bluetooth LE), 2.5a (Type-C port at 3 Mbit/s) and 2.6a (sound from the speaker) are done. The Nano is on the perfboard with the monitor's I2C wired: codec and monitor both answer, with and without video.

- Settled so far: VGA from the P4's pins with a 12-bit palette (`modules/kernel/video.md`), a new kernel in layers (`design.md` "Architecture").

- Hardware design finished 2026-12-22 (`design.md`, `pinout.md`). Only the bring-up tests are built.

- Video requirements discussed 2026-12-22 (`modules/kernel/video.md`): GUI and game modes. The dumb terminal and the text mode were removed the same day (DECISIONS). Left: what only the board can answer.

- Kernel design finished 2026-12-22 (Andre: "I believe so"): `design.md`, `DECISIONS.md`, `modules/kernel/posix.md`. Left for when it is built: small details ("To define") and what only the board can answer ("To test": memory protection, `vfork`, saving the log after a crash).

- Emulator (the kernel on a Linux PC): design finished 2026-12-24 (Andre). `design.md` "Emulator", tasks 6.1a-6.9. Built: the base (6.1a, 6.1b).

- 2026-12-25: the drivers' common part and the headers of all device types are built and documented (5.2a-5.2c), tested with fakes.

- 2026-12-25: the kernel runs on the Nano, with crash reports and its own tests (5.1a, 5.1b; `doc/internals/nano.md`). The emulator has a screen in memory, with screenshots (6.3a), and an optional window with keyboard and mouse (6.3b; `doc/internals/emulator.md` "Window"). Its SD card is an image file, sectors only (6.4; "SD card" there). It has a clock and NVRAM kept in its folder (6.6a) and sound, on the PC's speakers or into a WAV file (6.6b).

- 2026-12-26: the design of fs, the module for the files of the card, is finished (Andre): `design.md` "File systems", tasks 7.1-7.3, 11.1, 11.2. It also split the kernel above the drivers into modules: the resource path resolver, `ipc`, `database`, `ramdisk`, `rom`. The first two are designed since (7.4, 7.5); `ipc` is planned too (7.6a, 7.6b). Later the same day the whole list of kernel modules was settled (`design.md` "The kernel modules"), with `copy` as a new one. `TASKS.md` section 7 has one task per module, in the order to design and build them.

- 2026-12-26: the PC can load a program, run it, stop it even when stuck, and say where it crashed (6.2a; `doc/internals/platform.md`). `make run PROGRAM=hello` runs one in the emulator, and programs call the kernel by number: exit, sleep, log (6.2b; `doc/internals/process.md`, `calls.md`). `make test-memory` runs the tests with programs that check every memory access (6.2c; `emulator.md` "Memory checks"). On the Nano: 5.1c1, below.

- 2026-12-26: the emulator carries TCP and UDP through the PC (6.6c1; `doc/internals/emulator.md` "Network"). Since 6.6c2 it also has names, ping and two interfaces, and tests can cut the connection (`network_set_connected`).

- 2026-12-26: the design of kshell is finished (Andre): `design.md` "Kshell", tasks 4.1-4.3.

- 2026-12-26: the emulator has invented Wi-Fi networks, which connect its `wifi` interface (6.6d1; `doc/internals/emulator.md` "Wi-Fi").

- 2026-12-26: the emulator has invented Bluetooth, whose paired keyboard and mouse are a second device of their drivers (6.6d2; `doc/internals/emulator.md` "Bluetooth").

- 2026-12-26: every driver and module is a `Part`, in one list, with its status and counts of errors and restarts (4.1a; `doc/internals/parts.md`). `part_status` replaces `driver_status`. Since 4.1b a part can have a table of its values, which common code reads, changes and checks (`parts.md` "Values"). Since 4.1c it can also have actions, run by name (`parts.md` "Actions"), with `restart` for every driver, and the emulator's `sound`, `sd` and `network` have the first real tables of values.

- 2026-12-26: the platform can read the console, list the threads, describe the memory, check an address and freeze the other threads, on the PC and the Nano (4.2a; `doc/internals/platform.md`). A crash now freezes the others before it prints.

- 2026-12-26: all programs can be paused and let go on, on the PC (4.2b; `processes_pause` in `doc/internals/process.md`, `code_pause` in `platform.md`). The Nano's side is 5.1c3, below.

- 2026-12-26: the devices of a type can be borrowed from their module and given back (4.2c; `doc/internals/drivers.md` "Borrowing"). New rules for every module, in "Restarts" there: ignore events of devices you don't have, and releases of keys you didn't see pressed.

- 2026-12-26: kshell opens in the emulator's terminal, with Ctrl-\ (4.2d; `doc/user/kshell.md`, and `doc/internals/kernel-kshell.md` for how to add a command).

- 2026-12-26: kshell shows on the emulator's screen too, with the font Fortuna, and takes keys from every keyboard (4.2e; `doc/user/kshell.md`, `doc/internals/kernel-kshell.md` "The screen"). The kernel now leaves a black 960x540 from the start, until `windows` (7.17) exists.

- 2026-12-26: kshell shows and commands the drivers and modules: `show`, `set`, `do`, and `check`, which also runs when it opens (4.2f; `doc/user/kshell.md`, and `doc/internals/kernel-kshell.md` "Adding a check").

- 2026-12-26: kshell is complete until there are resources: `ps`, `tasks`, `heap`, `ram`, `wram` (4.2g); it opens after a kernel crash in an emulator with a terminal, and asks what to do when something is stuck for 5 s (4.2h); on the Nano it works over the cable, opened by BOOT or Ctrl-\, or by any key after a crash, with `make nano-kshell` (4.2i; `doc/user/kshell.md`, `doc/internals/nano.md` "Kshell"). Tests of the board can type in it (`keys=` in `test/nano/tests.txt`).

- 2026-12-26: the FAT code reads FAT and exFAT images through `kernel/volume.h`, the interface of all file systems (7.1a; `doc/internals/volume.md`). Since 7.1b it writes too, every call of `volume.h`. The FAT code trusts its caller not to remove, rename or reopen a file that is open (7.1d).

- 2026-12-26: the module fs mounts the card by itself, in the emulator (`make run CARD=card.img`) and with any disk driver, and other modules hear of it through `kernel/fs.h` (7.1c; `doc/internals/fs.md`). In kshell: `show fs`, `do fs unmount sd`.

- 2026-12-26: a file can have several users, and be removed, renamed or replaced while it is open; the dates of the last 512 changed are exact (7.1d; `doc/internals/volume.md` "Files that are open", `fs.md`).

- 2026-12-26: fs is finished (7.1e): it saves by itself, so an idle card can be pulled out; a card that was cut has a mark, and the log says so; open files go on after a restart of the driver (`doc/internals/fs.md`, `doc/user/cards.md`). A new disk driver must announce its cards inside `start`.

- 2026-12-27: `ramdisk`, the files of `/tmp`, is built, on the PC and the Nano (7.2; `doc/internals/ramdisk.md`). The shared tests of `volume.h` run on both.

- 2026-12-27: `rom`, the files of `/rom`, is built in the emulator (7.3a; `doc/internals/rom.md`): the folder `rom/` becomes an image. Since 7.3b also on the Nano: the flash has partitions (`doc/internals/nano.md` "The flash"), and `make nano-flash` writes the image too. The kernel is now at another address of the flash: 20 of the board's tests ran after that (`rom`, `accessible`, `drivers`, `log`, `system`, `crash`), so the next `/test` should run them all. In `make test-threads`, `programs` failed once and then passed alone 4 of 4.

- 2026-12-27: the PC's tests are reliable on a busy PC, and `kshell-crash` is fixed (429b255): `make test` and `make test-memory` pass with 24 busy loops on 4 cores. The board's tests and `make test-threads` have passed since, on the Raspberry Pi; with glibc 2.44, 6 tests of `test-threads` fail for that alone (OPEN_QUESTIONS). The tests of the card's files need `exfatprogs`.

- 2026-12-27: `mem_free_size()` runs on the Nano too (7.20): writing 1 MB to `/tmp` takes 14.7 ms, before 24.4.

- 2026-12-27: `make test-all` runs the whole battery, the board's at the same time as the PC's: 4 min 49 s with everything to compile, 1 min 48 s with nothing (`doc/internals/emulator.md` "All the suites"). `/test` uses it and reports test time apart from build time.

- 2026-12-27: a Bluetooth keyboard works through the C6 (2.4c, `bringup/ble-keyboard`): pairing, keys, Caps Lock light, coming back by itself. It can't type a number to confirm the pairing, and the key that wakes it is lost (`design.md` "Radio"). So one that can't type it must be held close (DECISIONS); how strong its signal must be is to be measured before 5.8 (OPEN_QUESTIONS).

- 2026-12-27: Wi-Fi, a Bluetooth keyboard, the card and the video work at the same time (2.4d, `bringup/radio-together`): data right, nothing lost, video in time. But the connected keyboard slows the Wi-Fi to 0.3-0.7 MB/s (`design.md` "Radio"; 2.4f, below).

- 2026-12-27: `.claude/skills/dev/queue.py` replaces `queue.sh` (6.9c; `UNATTENDED_QUEUE.md`), `TASKS.md` has the column `Needs`, and the board's lock is taken with `scripts/board-lock.sh` (6.9a). Tried on the Raspberry Pi with 3.2a and 6.5a at once: both pushed, in 13 and 16 minutes.

- 2026-12-27: a keyboard and a mouse work through a USB hub on the USB-A port, also after unplugging (2.5b, `bringup/usb-host`; `design.md` "Slow devices behind a hub"), with two bits of the chip that IDF doesn't set. The OS uses Espressif's USB libraries too (Andre; `modules/kernel/drivers.md`).

- 2026-12-27: the PC link's packets are built, and found again among text and damage (3.2a; `doc/internals/pc-link.md`). Nothing sends them yet.

- 2026-12-27: fs can mount a volume that isn't on a card as `sd` (6.5a; `fs_add_volume` in `doc/internals/fs.md`).

- 2026-12-27: the emulator's SD card is an ordinary folder of the PC, `~/.two-of-hearts/sd`, unless `CARD=` gives another folder or an image, or `NO_CARD=1` none (6.5b; `doc/internals/emulator.md` "SD card"). The tests' programs run with `--no-card`; by hand, give it too.

- 2026-12-27: the emulator has a socket, `link` in its folder, which is its cable (3.5a1; `doc/internals/emulator.md` "The link"): the log, kshell's text and keys, and `link_read`/`link_write` for the packets. After a crash without a terminal, kshell opens for whoever is connected.

- 2026-12-27: the PC link's connection is built: messages that arrive once and in order over a line that loses and damages data (3.2b; `doc/internals/pc-link.md` "The connection"). `TEST_SECONDS=300 build/pc/test/pc/pc-link-noise` tries it with random damage for longer than `make test` does.

- 2026-12-27: programs can look into every driver and module, change their values and run their actions, only for debugging, with the kernel call `introspect` (7.18; `doc/internals/introspection.md`). `pc-link` sends its structs as they are. A number of `error.h` that changes makes `INTROSPECTION_VERSION` go up.

- 2026-12-27: the module `pc-link` works in the emulator (3.5a2; `doc/internals/pc-link.md` "Requests"): a PC makes numbered requests over the socket, with the call `introspect`, so it can read and change values and run actions, also `restart` of the whole computer. Ctrl-\ over the socket opens kshell, which pauses the link. The PC's side is the Python package (below); the tool is below too.

- 2026-12-27: scripts and tests on the PC can start or join an emulator, and use its log, parts, values and actions, in Python (3.6a1; `scripts/pc_link`, `doc/internals/pc-tool.md`). A new error in `error.h`, or a new field or operation in `introspection.h`, goes also into `scripts/pc_link/library.c`: the build or the import fails without it.

- 2026-12-27: `scripts/pc-link.py` looks into a running emulator, with kshell's words, while its programs go on (3.6a2; `doc/user/pc-link.md`). A crash comes with the names of the functions. While kshell is open there, nothing answers it (OPEN_QUESTIONS).

- 2026-12-27: the PC link works on the Nano over the cable (3.5b; `doc/internals/nano.md` "The PC link"): `scripts/pc-link.py --nano` with all its commands and `reset`, and `Nano` in the Python package. 5 minutes of requests with log lines among them lost and damaged nothing, also with a busy PC. `test/pc/pc-link.py --nano` tests it, by hand after `make nano-flash`.

- 2026-12-27: the kernel's own tests are in one emulator, the test build, and each is asked for over the link (3.7a1; `doc/internals/emulator.md` "The test build"). By hand: `scripts/pc-link.py test NAME...`. The list is `test/tests.txt`. On the board too since 3.7a2 (below). `make test-threads` fails now and then on the Raspberry Pi, for short fixed times in some tests (OPEN_QUESTIONS).

- 2026-12-27: kshell answers a script (3.6b1; `doc/internals/kernel-kshell.md` "Commands from a script"): a line that begins with the byte 01 gets its output as plain text between marks, only on the cable, also after a crash. Packets of the PC link that arrive while kshell is open are no longer keys. The PC's side is below.

- 2026-12-27: on the Nano the PC link sends by interrupt, so its thread sleeps while a packet goes out (3.3; `doc/internals/nano.md` "The PC link"; numbers in `modules/kernel/pc-link.md`). The serial driver type is gone. By hand, `make nano-test TESTS="borrow crash:write"` fails: the long log that `borrow` leaves opens kshell's pager. In the order of the list all pass.

- 2026-12-27: the reports of USB and Bluetooth keyboards and mice become events (5.7a; `platform/shared/`, `doc/internals/drivers.md` "Writing a driver"), tested on the PC only. No driver uses it yet: 5.7c will.

- 2026-12-27: `scripts/pc-link.py kshell "show fs" heap` runs commands of kshell, in the emulator and with `--nano`, also after a crash (3.6b2; `doc/user/pc-link.md` "kshell"); in Python `computer.kshell(command)` and `close_kshell()`. The programs are paused meanwhile.

- 2026-12-27: the computer reads the monitor's EDID over the VGA cable, and the codec, on the same bus, is never disturbed by turning the monitor off or unplugging it (2.10, `bringup/ddc`; `design.md` "Monitor DDC"). The OS must free the bus at start. How it chooses 960x540 is an open question in `modules/kernel/video.md`.

- 2026-12-27: `bluetooth.h` has each peer's signal, and pairing can require the number (5.8a; `doc/internals/drivers.md` "bluetooth.h"). The emulator has a fourth peer, a keyboard that can't type the number (`emulator.md` "Bluetooth"). The Nano's side is 5.8b-5.8f.

- 2026-12-27: Ethernet works, alone and with the 960x540 video (2.8, `bringup/eth`, `bringup/eth-video`; `design.md` "Network"): 11 MB/s from the Nano, 8 to it, nothing wrong, and BOOT works after it stops. Receiving leaves the video almost no margin (OPEN_QUESTIONS). The board was left with `bringup/eth` in its flash: `make nano-flash` puts the kernel back.

- 2026-12-27: the board's tests go over the PC link, in the same test build as the emulator's (3.7a2; `doc/internals/nano.md` "Tests"): `scripts/pc-link.py --nano test`, which `make nano-test` uses. `nano.py` is gone. `scripts/pc-link.py kshell` without commands is the interactive kshell, with an emulator too. Each thread of the Nano has 2 KB of spare memory below its stack, so kshell works after a stack overflow. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-27: the Nano has its first driver, `i2c_bus` (5.4a; `doc/internals/nano.md` "The I2C bus"): the codec answers, `do i2c_bus scan` lists the chips, and drivers above it call `i2c_bus_exchange`. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-27: the Nano has a clock, `rtc`, the chip's own (5.4b; `doc/internals/nano.md` "The clock"): the time goes on through a restart by software, and is lost, and says so, after a reset or a power cut. A test of the board can ask for a restart by software before it, with the mark `restarted`. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-27: the Nano has NVRAM, `nvram`, over IDF's NVS (5.4c; `doc/internals/nano.md` "NVRAM"): 53 values of 1000 bytes fit, and a save takes up to 69 ms. One that can't be read has no device until `do nvram erase`. Nothing uses it yet. With it 5.4 is finished. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-27: programs that behave run on the Nano (5.1c1; `doc/internals/nano.md` "Programs"), with a stack of the kernel's own for their calls.

- 2026-12-27: a program that crashes on the Nano ends alone, and the log says what it did and where (5.1c2; `doc/internals/nano.md` "A program that crashes"). `scripts/pc-link.py --nano log` adds the function and line. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-27: the Nano finds the keyboards and mice of its USB-A port, also behind a hub (5.7b; `doc/internals/nano.md` "USB"), but no key reaches the kernel until 5.7c. Stopping and starting the library works, 20 restarts of 20 and 60 stops while it was finding devices; a restart brings the keyboard back in about a second. With it 15.7 KB of internal RAM are used. A report for Andre is in the queue's report. The board was left with the OS.

- 2026-12-27: the check for a card in the slot is measured (2.11, `bringup/card-check`; `design.md` "Disk"): 0.03 ms with a started card, 1.2 ms with the slot empty, and the video doesn't notice it, nor a card that goes in or out. The disk driver (5.6) is ready for `/dev`; read OPEN_QUESTIONS "How the Nano's disk driver looks for a card" first.

- 2026-12-27: the RK302's signal and its cost to the Wi-Fi are measured (2.4f, `bringup/ble-keyboard` with `MODE=signal`, `make together-keyboard`; `design.md` "Radio"): the limit to pair without a number can be -60 dBm, and with a keyboard connected the Wi-Fi sends about 1 MB/s whatever the connection's interval, which Andre wants investigated, with the slow download (all in OPEN_QUESTIONS). The board was left with `bringup/radio-together`: `make nano-flash` puts the OS back.

- 2026-12-27: the Nano has the link to the C6, the driver `c6` (5.8b; `doc/internals/nano.md` "The C6"): ready 1.9 s after the start, which it doesn't hold up, and 20 restarts of 20. If the C6 never answered, it can't be stopped, and only a restart of the computer helps. The OS's program has now 737 KB of its 2 MB. A report for Andre is in the queue's report: read it before 5.8c. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-27: the Nano runs programs completely: they are also stopped, even when stuck, and paused (5.1c3; `doc/internals/nano.md` "Stopping and pausing"), so kshell pauses them there too. The tests of programs are the same on both platforms. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-27: the Nano has the disk driver `sd` (5.6; `doc/internals/nano.md` "The microSD card"), with its crash calls, and `fs` mounts the card in the OS. Not tried: the card taken out and put in, and the crash calls after a real kernel crash. The board was left with the OS.

- 2026-12-28: programs on the Nano touch only their own memory (5.1d2; `doc/internals/nano.md` "Memory protection"; the trial is `bringup/protection`). `PROTECTION=0` builds without it. All of the board's tests ran on the code of 7.24 too: all pass but `rtc` and `sound`, which fail without this change as well (OPEN_QUESTIONS). The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-28: the Nano has sound, the driver `sound` (5.9; `doc/internals/nano.md` "Sound"), and `do sound tone` plays 1 kHz for half a second, also in the emulator. All drivers run together in the OS. The board was left with the OS.

- 2026-12-28: the new resolver finds and opens what is at any path; modules register with a type as text and start by themselves with `MODULE` (7.4, 7.23 to 7.25; `doc/internals/resolver.md`). `/tmp`, `/rom` and the cards are there. In kshell: `show resolver`, `do resolver find /tmp`. Nothing reads or writes by path yet (7.5a, 7.5b). They give their files, folders and links as its resources (`doc/internals/folder.md`). 7.23 to 7.25 were compiled for the Nano, and not run on it yet. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-28: no setting keeps the video's margin while the Wi-Fi receives (2.13, `make together-video`; `design.md` "Radio"): five were tried, and in 5 minutes one buffer was late. Andre chooses what gives, before 5.5 (OPEN_QUESTIONS). The board was left with `bringup/radio-together`: `make nano-flash` puts the OS back.

- 2026-12-28: databases in memory and JSON are built, in `resolver` (7.5a1; `doc/internals/database.md`), tested on both platforms. Nothing uses them yet. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-28: TOML text is built, with its comments (7.5a2; `doc/internals/database.md`), tested on both. The Nano reads 989 KB in 0.88 s. No program can use it before 7.5a6.

- 2026-12-28: a file can be given all its new contents at once, or nothing, also in a power cut, and tells its name (7.5a5; `replace` and `name` in `doc/internals/resolver.md`), on the cards, `/tmp` and the PC folder; `/rom` has only `name`. Nothing uses them yet: 7.5a6 will. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-28: databases and folders are read and changed by path, by the kernel only (7.5a3, `kernel/database.h`; `doc/internals/database.md` "Who sees a change"): changes stay with who made them until the flush. In kshell: `do resolver get /tmp a.txt/size`. Nothing uses the calls yet; files come with 7.5a6. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-28: streams of modules are built, for the kernel only (7.5b1, `kernel/stream.h`; `doc/internals/stream.md`): time limits, turns, and waiting for several; a module says `ERROR_NOTHING_NOW` and calls `resolver_ready`. In kshell: `do resolver read PATH`. Tested on both, on the board just before it was joined with 7.5a3. No module of the OS has a stream yet, and files as streams come with 7.5b2. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-28: `pc-link` takes the memory of a request only when it arrives (3.9; `doc/internals/pc-link.md`): the Nano has 265 KB more free memory. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-28: the values of a database or folder can be gone through, and moved, also between folders and databases (7.5a4; `doc/internals/database.md` "Going through the values", "Moving"), by the kernel only. Between two devices, moving files waits for `copy` (7.7). The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-28: files are read and written by path, as streams and as blocks, by the kernel only (7.5b2, `kernel/block.h`; `doc/internals/block.md`, `stream.md` "Files"). In kshell: `do resolver read PATH` shows the start of a file. Tested on both. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-28: the list of programs is now the module `process` (7.8a1; `kernel/process.h`, `kernel/process/`, `doc/internals/process.md`), with the same behavior. Tested on both. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-28: how much memory the kernel and kshell may use is in `platform_limits.h`, one in each platform's folder (7.27a; `doc/internals/platform.md` "platform_limits.h"), with the values it had. A new stack, or buffer of 1 KB or more kept for good, gets its size there. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-28: `make test-small`, also in `make test-all`, checks the kernel's memory against a budget that only Andre raises (7.27b; `doc/internals/emulator.md` "The memory budget"): the idle kernel with small limits takes 150 KB of 165. A new limit goes in `test/small/platform_limits.h` too. The board was left with the OS.

- 2026-12-28: the log's lines go to the console from a thread of their own (7.9a; `doc/internals/kernel-log.md`), so whoever logs doesn't wait: on the Nano 24 µs a call in a burst, in place of 251. Before ending or restarting the computer, or using the console directly in a test, call `log_drain`. Tested on both. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-28: TOML and JSON files open as databases, shared by all who have them open and saved whole (7.5a6; `doc/internals/database.md` "Files"), by the kernel only; `do resolver get FILE KEY` shows a value. A save of 2 KB on the Nano's card takes 22 ms. Two suites of tests at the same time on the Raspberry Pi make some tests fail that pass alone. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-28: streams in memory are built, pipes included, for the modules that will create them (7.5b3, `kernel/memory-stream.h`; `doc/internals/memory-stream.md`): bytes or messages with their sender, one reader each or everyone. No module creates one yet: `ipc` (7.6a) and `signals` (7.8c1) will. Tested on both. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-28: blocks in memory are built, for the modules that will create them, and `block_map` gives the contents of a block or file as memory, shared by all who map it and by the calls (7.5b4, `kernel/memory-block.h`, `kernel/block.h`; `doc/internals/block.md` "Mapping", `memory-block.md`), by the kernel only. A mapped file is saved at a flush and at the last close. Streams and blocks are done. Tested on both. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-28: the kernel hears of changes in a database, a file or a folder, by a stream (7.5c1, `db_subscribe`, `kernel/resolver/subscriptions.c`; `doc/internals/database.md` "Hearing of changes"). A module calls `resolver_changed` when a value changes by itself; none does yet, but for the folders of fs and `ramdisk` (7.5c2). Tested on both, but on the Nano before it was joined with 7.5b4. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-28: a folder tells who subscribed of files created in it, and of files that were written, when their last user closes them, in fs and `ramdisk` (7.5c2; `doc/internals/folder.md` "Telling of new and written files"). Tested on both. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-28: a database of a module opens as a stream or block with its TOML text, and a save changes only what was edited in it (7.5c3, `kernel/resolver/draft.c`, `db-compare.c`; `doc/internals/database.md` "As text"). `stream_flush` and `block_flush` have one more parameter, the bad line. Tested on both. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-28: a program finds its number, arguments, `env` and folder in its stack when it starts (7.8a2, `ProcessStart` in `kernel/process-start.h`; `doc/internals/process.md` "What a program finds when it starts"). `code_run` takes a struct, `CodeRun`. Only the kernel can give them, until `process_start` (7.8a3); `--program` gives only the name. Tested on both, with and without memory protection. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-28: kshell has a current folder, shown in the prompt, with `cd` and `ls`, and Tab completes paths, with quotes (4.3a, `kshell/path.c`, `commands-folders.c`; `doc/user/kshell.md` "Files and other resources"). A new command that takes a path uses `path_of` and `complete_path`. Tested on both. The global variables of the board's tests nearly fill its internal memory: 4 KB more and the test build crashed at the start ("Could not reserve internal/DMA pool"), so a new test takes its buffers from `mem_alloc`. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-28: kshell has `read`, `hexdump` and `write`, for files, streams, databases and blocks (4.3c, `kshell/commands-contents.c`; `doc/user/kshell.md` "Files and other resources"). A command asks `output_room` before it takes something from a stream. Tested on both; on the Nano, by hand, on `/tmp`. The board has the OS. `/tmp` of the Raspberry Pi is a small RAM disk: with several suites at once, tests that make cards or files there fail, and pass alone.

- 2026-12-28: kshell lets the programs run, `run [MS]`, and ends one, `kill NUMBER` (4.3b, `kshell/commands-programs.c`; `doc/user/kshell.md` "Letting the programs run"). A command can now ask, show its progress and be cancelled: `kshell_then`, `kshell_confirm`, `kshell_work` (`doc/internals/kernel-kshell.md` "A command that needs keys"), for 4.3e, 4.3g, 7.15i and 7.16d. Tested on both. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-28: kshell changes what is at a path: `set PATH KEY VALUE`, `unset`, `rm` and `mkdir`, and Tab completes the keys of a database (4.3d, `kshell/commands-change.c`; `doc/user/kshell.md` "Changing a value", "Removing and creating"). Its tests are on the PC only; tried by hand on the Nano, on `/tmp`. `help` now fills 23 of the 24 rows of a small terminal: with one more command it opens in the `less` mode there, and `test/pc/kshell.c` and its like, which wait for its first line, need a change. The board has the OS.

- 2026-12-28: kshell's editor is built, without files (4.3f, `kshell/editor.c`; `doc/internals/kernel-kshell.md` "Parts"): the text, the keys, the search and the screen, as a struct. No command uses it until 4.3g. Its text and keys are tested on both, its drawing on the PC only. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-28: the Nano has Bluetooth's radio and search, the driver `bt` over NimBLE (5.8c; `doc/internals/nano.md` "Bluetooth"). It can't pair yet: 5.8d is next, with Andre and the RK302. The first try got no answers from the C6 because of too little internal memory, which 5.12 fixed: a Bluetooth or Wi-Fi that falls silent may be that again. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-29: a file can be open as text and as a database at once, or mapped, by rules (7.5c4; `doc/internals/database.md` "A file as text and as a database"): one that is being written as text can't become a database, and a mapped one neither, nor the reverse; the text of an open database is a draft, saved as it was written if nobody else saved. With this 7.5 is finished, but for 7.5d (planned). A module with files needs `resize`, since streams and blocks do `OPEN_EMPTY` with it. Tested on both. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-29: kshell has its editor, `edit PATH`, for files and databases (4.3g, `kshell/commands-edit.c`; `doc/user/kshell.md` "The editor"). `help` now fills more than a terminal of 24 rows, and opens in the `less` mode there. `make test-all` wasn't run as one: `fs-saving` failed once in `make test-threads`, by a fixed time (OPEN_QUESTIONS), and passed alone. On the Nano, tried by hand on the card. The board has the OS.

- 2026-12-29: what is open can be described without its path, and a file that is open as a stream gives a block (7.5d; `doc/internals/stream.md` "stream_info", `block.md` "block_from_stream"). With this 7.5 is finished. A new module with files needs `details` in its resources, and a number from `resolver_new_device_number`. Tested on both. In `make test-threads`, on a Raspberry Pi busy with another session, `pc-link-tool.sh` and `kshell-cable` failed once each for their time limits, and `emulator.sh` once in `make test`; all passed when run again. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-29: `/proc` lists the running programs, `/proc/12/info` describes one, and removing `/proc/12` ends it (7.8a4, `kernel/process/folder.c`; `doc/internals/process.md` "In /proc"). What later tasks put in a program's folder goes in that file. Programs reach it only with the calls for databases (7.8b4); kshell can now (`ls`, `read`, `rm`). Tested on both; of `make test-threads`, only the tests it touches. The board was left with the test build: `make nano-flash` puts the OS back.
- 2026-12-29: `/shared` is there: streams, blocks, databases, folders and links that are created by name (7.6a, `kernel/ipc.c`; `doc/internals/ipc.md`). kshell has it (`ls`, `mkdir`, `rm`, `read`); programs reach it with the calls for databases (7.8b4). `created_folder_new`, `created_folder_open` and `created_folder_end` wait for `/proc/12/shared` (7.6b). Names and lists of folders in memory are now in `kernel/resolver/named.c`, for `ramdisk` too. Tested on both; of `make test-threads`, only the tests it touches. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-29: programs use streams (7.8b1, calls 6 to 11; `doc/internals/process.md` "What a program has open", `stream.md` "From a program"): files, `/shared` and anything else that `stream_open` opens. The next groups of calls (7.8b2 to 7.8b6) use `kernel/process/handles.h`, and get a file and a `case` in `close_open` of `handles.c`. The functions for the test programs go in `test/programs/resources.h`. Passed on both; on the Nano, before the merge with 7.6a, which was only compiled there. A race that could crash the Nano when `/proc` is read as a program starts is fixed. `streams` failed once in `make test` on a busy PC, in `test_fair`, and then passed 9 of 9. The board has the test build: `make nano-flash` puts the OS back.
- 2026-12-29: programs have names in `/proc` and settings (7.8c3, call 12, `kernel/process/names.c`; `doc/internals/process.md` "Settings", "Registered names"). Programs now have priorities of their own, below all the kernel's threads: on the Nano a thread of a test with `PRIORITY_NORMAL` that never sleeps leaves no time for programs, so such a thread gets `PRIORITY_PROGRAM_NORMAL`. `memory_limit` is only kept, until 7.8d2 and 7.8e1. `process_replace` (7.8e2) must keep the names. Tested on both. The board was left with the test build: `make nano-flash` puts the OS back.

- 2026-12-29: a program inherits what its parent gives it, by label (7.8b2, call 13, `kernel/process/inherited.c`; `doc/internals/process.md` "What a program inherits"). Streams, databases (7.8b4) and blocks (7.8b3) can be given. Tested on both. The board was left with the test build: `make nano-flash` puts the OS back.
- 2026-12-29: programs use databases and folders (7.8b4, calls 14 to 28, `kernel/process/calls-databases.c`; `doc/internals/database.md` "From a program", `calls.md`): so also `/proc`, `/shared`, and creating, moving and removing files. Only `db_close` saves, until `res_flush` (7.8b5). A database given to a child is tested too. `handle_close` takes the type. `use-databases.c` of `test/programs/` has an example of each call. Tested on both. The board was left with the test build: `make nano-flash` puts the OS back.
- 2026-12-29: programs use blocks, and map them (7.8b3, calls 29 to 35, `kernel/process/calls-blocks.c`; `doc/internals/block.md` "From a program"). The platform has `code_add_memory`, `code_remove_memory` and `mem_alloc_area` (`doc/internals/platform.md`), which 7.8d1 (stacks) and 7.8e1 (`memory_more`) need too; with memory protection a program has 8 areas for all of them, not 12. A module whose resource has `map` must take its memory from `mapping_memory`. An empty call takes 1.06 us on the board (0.96 before). Tested on both before it was put together with 7.8b4; after that, only in the emulator. The board was left with the test build: `make nano-flash` puts the OS back.
- 2026-12-29: programs wait for several streams, save now, and lock what they share (7.8b5, calls 36 to 39, `kernel/process/calls-resources.c`, `locks.c`; `doc/internals/process.md` "Waiting", "Locks"). The call `sleep` is gone: `res_wait` with no streams sleeps. Threads of a program (7.8d2) must call `process_locks_released` at the end of each. `test/kernel/program-tests.h` starts one test program many times, for new tests of calls. Tested on both. The board was left with a test build without `json`, `toml`, `fs-cards` and `fs-restart`: `make nano-flash` puts the OS back.
- 2026-12-29: programs ask what is open, and get a block of a file that they have as a stream (7.8b6, calls 40 and 41; `doc/internals/calls.md`). Each open keeps its path: `handle_path` (`handles.h`), which `waits_for` of 7.8d2 can use; `handle_add` takes it, `""` for what has none. Tested on both. The board was left with a test build without `json`, `toml`, `fs-cards` and `fs-restart`: `make nano-flash` puts the OS back.
- 2026-12-29: every program has `/proc/12/signals` (7.8c1, `kernel/process/signals.c`; `doc/internals/process.md` "signals"): "stop", and how its children ended. The kernel sends with `process_tell`. The module has a thread, `process` (`processes_start_thread`), which 7.8c2 uses too. `process_replace` (7.8e2) must make it "not opened" again (`answers_stop` in `Process`). `test-small` has 163 KB of the 165 of its budget: the next task that adds to the kernel may need Andre to raise it. Tested on both; on the Nano before it was put together with 7.8b5 and 7.8b6, which was only compiled there. The board was left with a test build without `json`, `toml`, `fs-cards` and `fs-restart`: `make nano-flash` puts the OS back.
- 2026-12-29: one program can be paused, with `/proc/12/pause` (7.8c2, `process_change_pause` in `kernel/process/process.c`; `doc/internals/process.md` "Pausing one"), apart from the pause of kshell (`paused` and `all_paused`). A new thread of a program (7.8d2) must look at both, and `code_pause` must then reach all its threads. A program that pauses itself is paused by the thread `process`. `make test-small` is still at 163 KB of 165. Tested on both. The board was left with a test build without `json`, `toml`, `fs-cards` and `fs-restart`: `make nano-flash` puts the OS back.
- Two tests fail on a busy computer, also without 7.8c1 (seen 2026-12-29; not fixed, OPEN_QUESTIONS): `kshell-edit` under ThreadSanitizer, and `emulator.sh` with "PC gone: silent". Alone, both pass.
- The test `mapped-files` fails now and then under ThreadSanitizer (seen 2026-12-29, 1 of 20 runs with five at once): `kernel_main` waits for `fs_next`, but fs tells the resolver of the card a little later. Probably from before 7.8b3; not fixed. The wait of `process-streams.c` (`fs_next` and a `stream_open` that answers "not found") would do. `subscriptions.c` waits in the same way.

## Next
- **For Andre: the board's test build is almost full**, 5.6 KB left of the 2 MB of the partition `kernel` (OPEN_QUESTIONS). `ipc-folders`, `process-streams`, `process-inherited`, `process-databases`, `process-blocks`, `db-compare`, `process-names`, `process-settings`, `process-waiting`, `process-locks`, `process-info`, `process-signals` and `kshell-less` already run only in the emulator, and so will those of the next tasks. The next one that adds to the kernel may not fit without taking another test away.
- By hand, for Andre (5.9): `scripts/pc-link.py --nano do sound tone` at volumes 30 and 100 (`set sound.volume 30`): no click or hiss before and after; then `do sound restart` while it sounds.
- By hand, for Andre (5.6): with the OS on the board, take the card out and put it in, watching `show sd`, `show fs`, the log, and the monitor for a blink of blue when there is video (`design.md` "Disk").
- **The Wi-Fi's speed (2026-12-28):** both causes are found (`design.md` "Radio"). Receiving is fixed in the bring-up, by a setting of lwIP that 5.10b takes over with the rest of `bringup/wifi/sdkconfig.defaults`. Sending with a Bluetooth keyboard is fast since 2.12: 3.4 MB/s in place of 1.3; the video's margin while receiving waits for Andre's answer (2.13, OPEN_QUESTIONS). The C6 has the firmware of 2.12, without sharing (`bringup/c6-firmware/build/c6-firmware.bin`, of 2026-12-28); the old one goes back with `make flash T=c6-update MODE=old` in `bringup/`, only on the Raspberry Pi. The board's test `c6` fails for lack of memory in the test build (5.12, to be planned). The board was left with `bringup/radio-together`: `make nano-flash` puts the OS back.
- **Kshell:** the next part, 4.3 (commands on resources, and the editor), is planned as 4.3e and 4.3h (4.3a to 4.3d, 4.3f and 4.3g are done). The kernel modules built from here on each need a table of values and actions (4.1).
- **PC link (2026-12-27):** the design is finished (Andre; 3.8, `design.md` "PC link"): almost all tests will go over it, through a new kernel module, `pc-link`. `TASKS.md` section 3 has its tasks in the order to build them. The new way to run the tests is built, in the emulator (3.7a1) and on the Nano (3.7a2). What is left (3.5c, 3.6c, 3.7b) is planned, but for the screen, and waits for `process` and `ipc`; 3.7b1, the documents, is done. The Nano's drivers and programs that waited for 3.7a2 are ready for `/dev`: 5.10b (5.9 is done). By hand, for Andre: pull the cable in the middle of `make nano-test`: it must end with a clear error. Also, `introspection` (7.18) is done. 3.2b (the connection), 3.5a1 (the emulator's socket), 3.5a2 (the module, in the emulator), 3.5b (the Nano), 3.6a1 (the Python package) and 3.6a2 (the tool) are done too. None of it needs the resources. Left for the WM or the widget library: how a test gets the list of widgets.
- **Audio (2026-12-28):** the design is finished (Andre; `modules/kernel/audio.md`): MIDI with AdLib instruments, samples as WAV. Planned as 7.14a to 7.14e; 7.14a is ready for `/dev`.
- **Files (2026-12-26):** 7.1 (fs) is done, on the PC only. Of the two questions about power cuts, the rename is fixed (7.19, 2026-12-27), and exFAT waits for `repair` (11.2). `ramdisk` (7.2) is done, on both. `rom` (7.3) is done, on both. The card as a PC folder (6.5) is done. The resolver (7.4) is done, on both (2026-12-28). On 2026-12-28 `resolver` and `view` became one module, `resolver`, designed again and finished (`modules/kernel/resolver.md`): 7.23, 7.24 and 7.25 changed what was built (done, on the PC; the Nano only compiles them, so a run of the board tests is still missing). 7.5a1 to 7.5a6, 7.5b1 to 7.5b4 and 7.5c1 to 7.5c4, and 7.5d, are done. Programs can use files only after those and `process` (7.8). `process` (7.8) is designed and planned (2026-12-28), as 7.8a1 to 7.8e5; 7.8a1 to 7.8a4, 7.8b1 to 7.8b6, 7.8c1 to 7.8c3 are done (programs start others by path and give them what they have open, use streams, and `/proc` is there, since 2026-12-29), and 7.8d1 and the trial 8.1 are next. Only 7.8e4 waits for a trial (7.8e3). `settings` (7.10) is designed and planned too (2026-12-28), as 7.10a to 7.10c. There is no `/mounts` (7.26, dropped): `format` and `repair` are commands of kshell, which end the OS; their design is finished (2026-12-28, `modules/apps/format.md`), and 11.1b and 11.2 are ready for `/planning`. `net` (7.15) is designed and planned (2026-12-28), as 7.15a to 7.15j; 7.15a needs nothing; `audio` (7.14) is planned. **Next to design: `windows` (7.17)**. Our own C library is now a task (9.1), to design after `process`.
- **The emulator goes first (Andre, 2026-12-25):** Andre is travelling, away from the bench, so nothing that needs hands on the board. Section 6 can be built before the board's drivers. 5.1a, 5.1b, 5.2, 6.1a, 6.1b, 6.2a-6.2c, 6.3a, 6.3b, 6.4, 6.5a, 6.5b, 6.6a, 6.6b, 6.6c1, 6.6c2, 6.6d1, 6.6d2 and 5.11 (the new names) are done. 6.9 (several developments at once, and a queue that starts the ready tasks by itself) is done; the queue always runs on the Raspberry Pi.
- Design first (Andre, 2026-12-22): discuss and document, in this order: hardware, kernel, window manager, applications. Andre says when a stage is finished; don't start the next one before. No task planning yet, except for the bring-up and the emulator. **Next stage: the window manager, but Andre doesn't want to discuss it yet (2026-12-22).** What he has said so far is in `design.md` "Window manager". Meanwhile, the hardware bring-up goes on (Andre, 2026-12-23). The clock (2.9): the cell waits for the result of 2.9a (OPEN_QUESTIONS). First question for the window manager: overlapping windows, tiles, or one program at a time.
- How to discuss with Andre: one short question per message, with Claude's pick, and nothing else to answer.
- **5.7c** (USB keyboard and mouse as devices) is ready, but needs Andre there, after he has read the report of 5.7b.
- By hand, for Andre (5.4a): SCL to ground on the Qwiic connector, then `do i2c_bus restart`: the log must name the line. Without the wire, another restart brings the bus back.
- By hand, for Andre (4.2i): with `make nano-flash`, then `make nano-kshell`, press BOOT and release it: kshell must open. Only the same pulse sent by the PC was tried.
- By hand, for Andre (6.3b): in `make run WINDOW=1`, how the capture of the mouse feels, resizing, and the lights in the title. Also how it feels to type in kshell there (4.2e): Ctrl+Shift+F12 opens it, on the screen. Nothing uses the mouse yet, so its first real try is with the first program or module that does. The same for the ear (6.6b): the speakers were only tried with SDL's `dummy` driver, so the first real try is with the module `audio`.
