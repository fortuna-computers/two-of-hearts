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
| 2.4c Bluetooth LE keyboard (Rii RK302): pairing with a typed number, keys, and coming back by itself. Needs Andre there. Plan: `.claude/plans/ble-keyboard.md`. | ✅ | ✅ | M | Opus |
| 2.4d Wi-Fi and Bluetooth together with the microSD and the video. | ✅ | ✅ | | |
| 2.4e Bluetooth LE mouse, when Andre has one. | ✅ | ✅ | | |
| 2.5b USB: a keyboard and a mouse through a hub on the USB-A port. Needs Andre there. Plan: `.claude/plans/usb-host.md`. | ✅ | ✅ | M | Opus |
| 2.8a Ethernet alone: a link and data at 100 Mbit/s over a cable to the Raspberry Pi, unplugging, and BOOT after it stops. Needs Andre there for part of it. Plan: `.claude/plans/eth.md`. | ✅ | ✅ | M | Opus |
| 2.8b Ethernet together with the 960x540 video. After 2.8a. Plan: `.claude/plans/eth-video.md`. | ✅ | ✅ | M | Opus |
| 2.9b The time survives power-off: with an ML2032 on the battery connector, or a DS3231 module on the Qwiic connector. After 2.9a. | ✅ | | | |
| 2.10 The I2C connection to the monitor over the VGA connector (DDC, through the level shifter): read its EDID. Needs Andre to wire it, and there at the end. Plan: `.claude/plans/ddc.md`. | ✅ | ✅ | S | Opus |
| 2.11 The check for a card in the microSD slot: how long it takes with a card and with the slot empty, and with the 960x540 video (`design.md` "Disk"). Needs Andre there to take the card out. | ✅ | ✅ | | |

### 3. PC link and test tools

| Task | Designed | Planned | Effort | Model |
|---|:-:|:-:|---|---|
| 3.8 Discuss the PC link's design again, from its goal on (Andre, 2026-12-27: he had misunderstood it). Before all others here. Starting points: `design.md` "PC link", DECISIONS "The cable is in one of two states", "Tests over the PC link do everything a user can do". | | | | Opus |
| 3.2 Packet code: portable C that builds packets, separates them from the log text, checks and resends them; tested on the PC with damaged data. `design.md` "The protocol". | | | | |
| 3.3 The serial port's owner on the board: log and packets go out without mixing; what arrives goes to the link or to kshell. After 3.2 and the serial driver (section 5). | | | | |
| 3.5 The kernel module `pc-link`: turns the PC's requests into the calls programs use, those of `introspection` (7.18) included. Also on the emulator, through a local socket. After 3.3 and the kernel's resources (section 7). | | | | |
| 3.6 PC tool, commands: copy files, run a program and get its output, screenshot, send keys, restart; only through paths. Also kshell commands from a script. Grown from `scripts/nano.py`. After 3.5. | | | | |
| 3.7 Test runner, on the board or the emulator, grown from 5.1a's, with the one test build (DECISIONS "One test build, with the whole OS and the kernel's tests"); replaces Ace's test tools and updates the texts that name them. After 3.6. | | | | |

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
| 6.7 `/dev/emulator`: faults for tests (card out and in, power cut, which also loses what wasn't flushed to the card). After 6.4. | ✅ | | | |
| 6.8 Board speed mode: screen copies and SD card at the board's measured speeds. After the window manager (section 12). | ✅ | ✅ | | |
| 6.9 Rules for two developments at once, with a lock only for the board: working agreement and skills. After 6.3b. | ✅ | | | Opus |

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
