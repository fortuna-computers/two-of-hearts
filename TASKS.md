# Tasks

The roadmap: open tasks only, one table per numbered section. Designed: ✅ when the design is done, or none is needed (only major items need one); empty: a `/design` session comes first. Planned: ✅ when a plan exists in `.claude/plans/` (the row names it), or none is needed because Claude can work everything out without Andre; empty: a `/planning` or `/devplan` session comes first. Never Planned without Designed. A task whose main choices are in DECISIONS, or in the design of the task it comes after, needs no design of its own: its plan session settles the rest. Needs: what must be done first, separated by commas: task numbers, `Andre` when the task can't be done without him there, or any other thing in a few words; empty when nothing is needed. A number counts as done when no open row is that task or a part of it (`7.5a` or `7.5a2` for `7.5`, never `7.50`) and `.claude/TASKS_DONE.md` has it or a part of it. Effort: S/M/L, set when a plan is written. Model: the recommended one to develop the task with. Task numbers never change. When a task is implemented, its row moves to `.claude/TASKS_DONE.md` under the same section heading. Keep rows short.

### 1. Design

| Task | Needs | Designed | Planned | Effort | Model |
|---|---|:-:|:-:|---|---|
| 1.1 Design interview: the open design questions in `.claude/design.md`. Hardware is finished; left: window manager, applications. | Andre | | | | Opus |

### 2. Hardware bring-up

Small test firmwares that prove each part of the board. None depends on the OS design.

| Task | Needs | Designed | Planned | Effort | Model |
|---|---|:-:|:-:|---|---|
| 2.4e Bluetooth LE mouse, when Andre has one. | Andre | ✅ | ✅ | | |
| 2.5b USB: a keyboard and a mouse through a hub on the USB-A port. Plan: `.claude/plans/usb-host.md`. | Andre | ✅ | ✅ | M | Opus |
| 2.8a Ethernet alone: a link and data at 100 Mbit/s over a cable to the Raspberry Pi, unplugging, and BOOT after it stops. Plan: `.claude/plans/eth.md`. | Andre | ✅ | ✅ | M | Opus |
| 2.8b Ethernet together with the 960x540 video. Plan: `.claude/plans/eth-video.md`. | 2.8a, Andre | ✅ | ✅ | M | Opus |
| 2.9b The time survives power-off: with an ML2032 on the battery connector, or a DS3231 module on the Qwiic connector. | Andre | ✅ | | | |
| 2.10 The I2C connection to the monitor over the VGA connector (DDC, through the level shifter): read its EDID. Andre wires it, and is there at the end. Plan: `.claude/plans/ddc.md`. | Andre | ✅ | ✅ | S | Opus |
| 2.11 The check for a card in the microSD slot: how long it takes with a card and with the slot empty, and with the 960x540 video (`design.md` "Disk"). Andre takes the card out. | Andre | ✅ | ✅ | | |

### 3. PC link and test tools

In the order to build them. 3.2a to 3.7a need no resources, so they can come before the rest of section 7.

| Task | Needs | Designed | Planned | Effort | Model |
|---|---|:-:|:-:|---|---|
| 3.2a Packets: built, checked, and separated from the log text around them. Starts `doc/internals/pc-link.md`, to which each later task adds. Plan: `.claude/plans/pc-link-packets.md`. | | ✅ | ✅ | M | Opus |
| 3.2b The connection: hello, confirming, resending, silence, pause; tested with a line that damages data. Plan: `.claude/plans/pc-link-connection.md`. | 3.2a | ✅ | ✅ | M | Opus |
| 3.5a1 The emulator's cable: a socket in its folder, with the log and kshell, ready for packets. Plan: `.claude/plans/pc-link-socket.md`. | | ✅ | ✅ | M | Opus |
| 3.5a2 The module `pc-link`, in the emulator: numbered requests, with the calls of `introspection` (values, actions, restart). Plan: `.claude/plans/pc-link-module.md`. | 3.2b, 3.5a1, 7.18 | ✅ | ✅ | M | Opus |
| 3.6a1 The connection from Python: a package for scripts and tests, with the packet code in C. Plan: `.claude/plans/pc-link-python.md`. | 3.5a2 | ✅ | ✅ | M | Opus |
| 3.6a2 The PC tool `scripts/pc-link.py`: shows the log and crash reports, reads and changes values, runs actions. Plan: `.claude/plans/pc-link-tool.md`. | 3.6a1 | ✅ | ✅ | M | Opus |
| 3.5b `pc-link` on the Nano, over the cable, without the driver `uart`; and the PC tool with it. Starts with a short trial of the packets on the cable. Plan: `.claude/plans/pc-link-nano.md`. | 3.5a2, 3.6a2 | ✅ | ✅ | M | Opus |
| 3.7a1 The one test build, in the emulator: the kernel's tests become actions of `pc-link`, and `make test` runs them so. Plan: `.claude/plans/test-build.md`. | 3.6a2 | ✅ | ✅ | M | Opus |
| 3.7a2 The one test build, on the Nano. Replaces `nano.py`. Plan: `.claude/plans/test-build-nano.md`. | 3.5b, 3.7a1 | ✅ | ✅ | M | Opus |
| 3.6b PC tool: runs kshell commands from a script, also after a crash. | 3.6a | ✅ | | | |
| 3.3 The module `serial`, owner of the port on the Nano: log and packets go out at full speed without mixing, and what arrives goes to `pc-link` or to kshell. | 3.5b, 5.3 | ✅ | | | Opus |
| 3.5c `pc-link`: the calls for resources, by path. What the PC opened or started ends with the link. | 3.5a, 7.4, 7.5, 7.8 | ✅ | | | Opus |
| 3.6c PC tool: copies files, runs a program and gets its output, takes screenshots, sends keys and mouse events. Only the last two need 7.12 and 7.17. | 3.5c, 7.12, 7.17 | ✅ | | | |
| 3.7b Tests that use the system as a user does, step by step from the PC. Replaces Ace's test tools and updates the texts that name them. | 3.6c, 3.7a | ✅ | | | |

### 4. Kshell and kshell terminal

| Task | Needs | Designed | Planned | Effort | Model |
|---|---|:-:|:-:|---|---|
| 4.3 Kshell's commands on resources, `run`, `kill` and the text editor. | 7.4, 7.5, 7.7, 7.8 | ✅ | | | |

### 5. Kernel drivers (ESP32-P4) and interfaces

| Task | Needs | Designed | Planned | Effort | Model |
|---|---|:-:|:-:|---|---|
| 5.1c Programs on the Nano: load, run, stop even when stuck, catch a crash. Starts with a trial of the stop. Notes in `design.md` "Platforms". | | ✅ | | | Opus |
| 5.3 Nano: serial driver, with its crash calls. Plan: `.claude/plans/nano-serial.md`. | | ✅ | ✅ | M | Opus |
| 5.4 Nano: I2C bus, RTC and NVRAM. | | ✅ | | | |
| 5.5 Nano: screen driver, with paced copies and its crash call if the board can do it. | 5.4 | ✅ | | | |
| 5.6 Nano: disk driver for the microSD, with its crash calls if the board can do them. | 2.11 | ✅ | ✅ | | |
| 5.7 Nano: keyboard and mouse over USB. | 2.5b | ✅ | | | |
| 5.8 Nano: Bluetooth control (the driver `bt`), with keyboard and mouse. | 5.7 | ✅ | | | |
| 5.9 Nano: sound driver. | 5.4 | ✅ | | | |
| 5.10 Nano: network and Wi-Fi control, over Wi-Fi and Ethernet. | 2.8b | ✅ | | | |

### 6. Emulator and its kernel drivers

| Task | Needs | Designed | Planned | Effort | Model |
|---|---|:-:|:-:|---|---|
| 6.5a fs mounts a volume that isn't a disk: `fs_add_volume`. Plan: `.claude/plans/fs-add-volume.md`. | | ✅ | ✅ | S | Opus |
| 6.5b SD card as a PC folder, and the default one. Plan: `.claude/plans/card-folder.md`. | 6.5a | ✅ | ✅ | M | Opus |
| 6.8 Board speed mode: screen copies and SD card at the board's measured speeds. | the window manager | ✅ | ✅ | | |
| 6.9c The queue runs up to three sessions at once, each in a worktree, and starts by itself every task that is ready. Built; left: its trial on the Raspberry Pi with two real tasks. Plan: `.claude/plans/parallel-queue.md`. | Andre | ✅ | ✅ | M | Opus |

### 7. Kernel modules

One row per module, in the order to design and build them (not the order of the numbers, which never change). The responsibilities are in `design.md` "The kernel modules". A module without ✅ in Designed is designed first, in its own `/design`, then planned.

| Task | Needs | Designed | Planned | Effort | Model |
|---|---|:-:|:-:|---|---|
| 7.4 `resolver`: finds which module owns a path. Everything that opens by path needs it. Designed; plan it with `view` (7.5): they share the struct that modules register. | | ✅ | | | Opus |
| 7.5 `view`: streams, blocks and databases, in files of any volume or in memory; TOML and JSON. Designed: `modules/kernel/view.md`. | | ✅ | | | Opus |
| 7.8 `process`: `/proc`, programs, threads, memory, `signals`; what each program has open, locks and waiting. Its folders and entries are databases of `view` (7.5). Large: may be designed in parts. | 7.4, 7.5 | | | | Opus |
| 7.6 `ipc`: the streams, blocks, databases and mutexes that programs create, in `/share` and `/proc`. | 7.8 | ✅ | | | Opus |
| 7.9 `system`: `/dev/clock`, `power`, `random`, `null`, `log`. The simplest devices, so the first to try the way from a program to a device. | 7.8 | ✅ | | | Opus |
| 7.10 `settings`: `/settings`, its two layers, the secrets, and `/settings/mounts`. | 7.5 | | | | Opus |
| 7.11 `storage`: `/dev/storage/sd`, the raw card and its details. | 7.8 | ✅ | | | Opus |
| 7.7 `copy`: copies and moves between places, and their jobs. | 7.8 | ✅ | | | Opus |
| 7.12 `input`: `/dev/keyboard` and `/dev/mouse`, also written by the PC (3.8), with positions for the mouse. | 7.8 | ✅ | | | Opus |
| 7.17 `windows`: `/dev/screen` (video mode, framebuffer, palette) and, on top of it and of `input`, the windows: offscreen buffers, z-order, drawing, damage, who gets the input. `/dev/screen` can be designed and built first; the windows go with the window manager's design (section 12). Includes the former 7.13. Takes over setting the mode at the start from kshell (4.2e). | 7.8, 7.10, 7.12 | | | | Opus |
| 7.14 `audio`: `/dev/audio`, mixer, synthesizer, beep. | 7.8, 7.10 | | | | Opus |
| 7.15 `net`: `/net`, connections, names, Wi-Fi. | 7.8, 7.10 | | | | Opus |
| 7.16 `bluetooth`: `/dev/bluetooth`, searching and pairing. | 7.10, 7.12 | ✅ | | | Opus |
| 7.18 The module `introspection`: kernel calls with which one program in the GUI, and the PC link (3.8), for debugging and testing, read and change the values of every driver and module and run their actions. DECISIONS "The module `introspection`: kernel calls for debugging, not `/kernel`". Plan: `.claude/plans/introspection.md`. | | ✅ | ✅ | M | Opus |
| 7.21 `i2c`: `/dev/i2c`, the I2C bus for programs. | 5.4, 7.8 | ✅ | | | Opus |
| 7.22 `serial`: `/dev/serial`, the serial port for programs. | 3.3, 5.3, 7.8 | ✅ | | | Opus |

### 8. POSIX layer

### 9. C compiler and SDK

### 10. Program libraries

### 11. Shell and terminal applications

| Task | Needs | Designed | Planned | Effort | Model |
|---|---|:-:|:-:|---|---|
| 11.1 `format`: prepares a card as FAT32 or exFAT, through `/dev/storage/sd/data`. | 7.11 | ✅ | | | |
| 11.2 `repair`: checks a FAT card and frees lost space, through `/dev/storage/sd/data`. exFAT later, with its half-written names (`modules/kernel/fs.md`). | 7.11 | ✅ | | | |

### 12. Window manager

### 13. Graphical applications
