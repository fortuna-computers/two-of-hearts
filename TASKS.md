# Tasks

The roadmap: open tasks only, one table per numbered section. Designed: ✅ when the design is done, or none is needed (only major items need one); empty: a `/design` session comes first. Planned: ✅ when a plan exists in `.claude/plans/` (the row names it), or none is needed because Claude can work everything out without Andre; empty: a `/planning` or `/devplan` session comes first. Never Planned without Designed. A task whose main choices are in DECISIONS, or in the design of the task it comes after, needs no design of its own: its plan session settles the rest. Effort: S/M/L, set when a plan is written. Model: the recommended one to develop the task with. Task numbers never change. When a task is implemented, its row moves to `.claude/TASKS_DONE.md` under the same section heading. Keep rows short.

### 1. Design

| Task | Designed | Planned | Effort | Model |
|---|:-:|:-:|---|---|
| 1.1 Design interview: the open design questions in `.claude/design.md`. Hardware is finished; left: window manager, applications. | | | | Opus |

### 2. Hardware bring-up

Small test firmwares that prove each part of the board. None depends on the OS design.

| Task | Designed | Planned | Effort | Model |
|---|:-:|:-:|---|---|
| 2.4d Wi-Fi and Bluetooth together with the microSD and the video. | ✅ | ✅ | | |
| 2.4e Bluetooth LE mouse, when Andre has one. | ✅ | ✅ | | |
| 2.5b USB: a keyboard and a mouse through a hub on the USB-A port. Needs Andre there. Plan: `.claude/plans/usb-host.md`. | ✅ | ✅ | M | Opus |
| 2.8a Ethernet alone: a link and data at 100 Mbit/s over a cable to the Raspberry Pi, unplugging, and BOOT after it stops. Needs Andre there for part of it. Plan: `.claude/plans/eth.md`. | ✅ | ✅ | M | Opus |
| 2.8b Ethernet together with the 960x540 video. After 2.8a. Plan: `.claude/plans/eth-video.md`. | ✅ | ✅ | M | Opus |
| 2.9b The time survives power-off: with an ML2032 on the battery connector, or a DS3231 module on the Qwiic connector. After 2.9a. | ✅ | | | |
| 2.10 The I2C connection to the monitor over the VGA connector (DDC, through the level shifter): read its EDID. Needs Andre to wire it, and there at the end. Plan: `.claude/plans/ddc.md`. | ✅ | ✅ | S | Opus |
| 2.11 The check for a card in the microSD slot: how long it takes with a card and with the slot empty, and with the 960x540 video (`design.md` "Disk"). Needs Andre there to take the card out. | ✅ | ✅ | | |

### 3. PC link and test tools

In the order to build them. 3.2a to 3.7a need no resources, so they can come before the rest of section 7.

| Task | Designed | Planned | Effort | Model |
|---|:-:|:-:|---|---|
| 3.2a Packets: built, checked, and separated from the log text around them. Starts `doc/internals/pc-link.md`, to which each later task adds. Plan: `.claude/plans/pc-link-packets.md`. | ✅ | ✅ | M | Opus |
| 3.2b The connection: hello, confirming, resending, silence, pause; tested with a line that damages data. After 3.2a. Plan: `.claude/plans/pc-link-connection.md`. | ✅ | ✅ | M | Opus |
| 3.5a The module `pc-link`, in the emulator, over a local socket: numbered requests, with the calls of `introspection` (values, actions, restart). After 3.2b and 7.18. | ✅ | | | Opus |
| 3.6a The PC tool's base: connects, shows the log and crash reports, reads and changes values, runs actions. Its plan chooses the language, of the tool and of the tests that run from the PC. After 3.5a. | ✅ | | | Opus |
| 3.5b `pc-link` on the Nano, over the cable, without the driver `uart`: with `console_read` and `console_write`, as tests with fake drivers need. After 3.5a. | ✅ | | | Opus |
| 3.7a The one test build and its runner, in the emulator and on the Nano: the kernel's tests become actions of `pc-link` (DECISIONS "One test build, with the whole OS and the kernel's tests"). Replaces the tests of `nano.py`. After 3.5b and 3.6a. | ✅ | | | Opus |
| 3.6b PC tool: runs kshell commands from a script, also after a crash. After 3.6a. | ✅ | | | |
| 3.3 The module `serial`, owner of the port on the Nano: log and packets go out at full speed without mixing, and what arrives goes to `pc-link` or to kshell. After 3.5b and 5.3. | ✅ | | | Opus |
| 3.5c `pc-link`: the calls for resources, by path. What the PC opened or started ends with the link. After 3.5a, 7.4, 7.5 and 7.8. | ✅ | | | Opus |
| 3.6c PC tool: copies files, runs a program and gets its output, takes screenshots, sends keys and mouse events. After 3.5c, and for the last two 7.12 and the module `windows` (7.17). | ✅ | | | |
| 3.7b Tests that use the system as a user does, step by step from the PC. Replaces Ace's test tools and updates the texts that name them. After 3.6c and 3.7a. | ✅ | | | |

### 4. Kshell and kshell terminal

| Task | Designed | Planned | Effort | Model |
|---|:-:|:-:|---|---|
| 4.3 Kshell's commands on resources, `run`, `kill` and the text editor. After 4.2, 7.1, 7.4, 7.5, 7.7 and 7.8. | ✅ | | | |

### 5. Kernel drivers (ESP32-P4) and interfaces

| Task | Designed | Planned | Effort | Model |
|---|:-:|:-:|---|---|
| 5.1c Programs on the Nano: load, run, stop even when stuck, catch a crash. Starts with a trial of the stop. After 5.1b and 6.2b. Notes in `design.md` "Platforms". | ✅ | | | Opus |
| 5.3 Nano: serial driver, with its crash calls. After 5.1b and 5.2b. Plan: `.claude/plans/nano-serial.md`. | ✅ | ✅ | M | Opus |
| 5.4 Nano: I2C bus, RTC and NVRAM. After 5.1a and 5.2c. | ✅ | | | |
| 5.5 Nano: screen driver, with paced copies and its crash call if the board can do it. After 5.4. | ✅ | | | |
| 5.6 Nano: disk driver for the microSD, with its crash calls if the board can do them. After 2.11, 5.1b and 5.2b. | ✅ | ✅ | | |
| 5.7 Nano: keyboard and mouse over USB. After 2.5b, 5.1a and 5.2b. | ✅ | | | |
| 5.8 Nano: Bluetooth control (the driver `bt`), with keyboard and mouse. After 2.4c and 5.7. | ✅ | | | |
| 5.9 Nano: sound driver. After 5.4. | ✅ | | | |
| 5.10 Nano: network and Wi-Fi control, over Wi-Fi and Ethernet. After 2.4d, 2.8b, 5.1a and 5.2c. | ✅ | | | |

### 6. Emulator and its kernel drivers

| Task | Designed | Planned | Effort | Model |
|---|:-:|:-:|---|---|
| 6.5a fs mounts a volume that isn't a disk: `fs_add_volume`. Plan: `.claude/plans/fs-add-volume.md`. | ✅ | ✅ | S | Opus |
| 6.5b SD card as a PC folder, and the default one. After 6.5a. Plan: `.claude/plans/card-folder.md`. | ✅ | ✅ | M | Opus |
| 6.8 Board speed mode: screen copies and SD card at the board's measured speeds. After the window manager (section 12). | ✅ | ✅ | | |
| 6.9a Parallel developments, the rules: the column `Needs` in this file, one lock for the board from any folder (`scripts/board-lock.sh`), working agreement and skills. Plan: `.claude/plans/parallel-rules.md`. | ✅ | ✅ | S | Sonnet |
| 6.9b Trial: two unattended Claude sessions at once, each in a worktree. Needs Andre near. Plan: `.claude/plans/parallel-trial.md`. | ✅ | ✅ | S | Sonnet |
| 6.9c The queue runs up to three sessions at once, each in a worktree, and starts by itself every task that is ready. After 6.9a and 6.9b. Plan: `.claude/plans/parallel-queue.md`. | ✅ | ✅ | M | Opus |

### 7. Kernel modules

One row per module, in the order to design and build them (not the order of the numbers, which never change). The responsibilities are in `design.md` "The kernel modules". A module without ✅ in Designed is designed first, in its own `/design`, then planned.

| Task | Designed | Planned | Effort | Model |
|---|:-:|:-:|---|---|
| 7.4 `resolver`: finds which module owns a path. Everything that opens by path needs it. Designed; plan it with `view` (7.5): they share the struct that modules register. | ✅ | | | Opus |
| 7.5 `view`: streams, blocks and databases, in files of any volume or in memory; TOML and JSON. Designed: `modules/kernel/view.md`. Before `process`, whose folders and entries are databases. | ✅ | | | Opus |
| 7.8 `process`: `/proc`, programs, threads, memory, `signals`; what each program has open, locks and waiting. Large: may be designed in parts. After 6.2b, 7.4 and 7.5. | | | | Opus |
| 7.6 `ipc`: the streams, blocks, databases and mutexes that programs create, in `/share` and `/proc`. After 7.8. | ✅ | | | Opus |
| 7.9 `system`: `/dev/clock`, `power`, `random`, `null`, `log`. The simplest devices, so the first to try the way from a program to a device. After 7.8. | ✅ | | | Opus |
| 7.10 `settings`: `/settings`, its two layers, the secrets, and `/settings/mounts`. After 7.1, 7.3 and 7.5. | | | | Opus |
| 7.11 `storage`: `/dev/storage/sd`, the raw card and its details. After 7.1 and 7.8. | ✅ | | | Opus |
| 7.7 `copy`: copies and moves between places, and their jobs. After 7.1, 7.2 and 7.8. | ✅ | | | Opus |
| 7.12 `input`: `/dev/keyboard` and `/dev/mouse`, also written by the PC (3.8), with positions for the mouse. After 7.8. | ✅ | | | Opus |
| 7.17 `windows`: `/dev/screen` (video mode, framebuffer, palette) and, on top of it and of `input`, the windows: offscreen buffers, z-order, drawing, damage, who gets the input. After 7.8, 7.10 and 7.12. `/dev/screen` can be designed and built first; the windows go with the window manager's design (section 12). Includes the former 7.13. Takes over setting the mode at the start from kshell (4.2e). | | | | Opus |
| 7.14 `audio`: `/dev/audio`, mixer, synthesizer, beep. After 7.8 and 7.10. | | | | Opus |
| 7.15 `net`: `/net`, connections, names, Wi-Fi. After 6.6c2, 6.6d1, 7.8 and 7.10. | | | | Opus |
| 7.16 `bluetooth`: `/dev/bluetooth`, searching and pairing. After 6.6d2, 7.10 and 7.12. | ✅ | | | Opus |
| 7.18 The module `introspection`: kernel calls with which one program in the GUI, and the PC link (3.8), for debugging and testing, read and change the values of every driver and module and run their actions. DECISIONS "The module `introspection`: kernel calls for debugging, not `/kernel`". After 4.1c. | ✅ | | | Opus |
| 7.21 `i2c`: `/dev/i2c`, the I2C bus for programs. After 5.4 and 7.8. | ✅ | | | Opus |
| 7.22 `serial`: `/dev/serial`, the serial port for programs. After 3.3, 5.3 and 7.8. | ✅ | | | Opus |

### 8. POSIX layer

### 9. C compiler and SDK

### 10. Program libraries

### 11. Shell and terminal applications

| Task | Designed | Planned | Effort | Model |
|---|:-:|:-:|---|---|
| 11.1 `format`: prepares a card as FAT32 or exFAT, through `/dev/storage/sd/data`. After 7.11. | ✅ | | | |
| 11.2 `repair`: checks a FAT card and frees lost space, through `/dev/storage/sd/data`. exFAT later, with its half-written names (`modules/kernel/fs.md`). After 7.11. | ✅ | | | |

### 12. Window manager

### 13. Graphical applications
