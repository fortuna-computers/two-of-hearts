# Tasks

The roadmap: open tasks only, one table per numbered section. Planned: ✅ when a plan exists in `.claude/plans/`. Effort: S/M/L, set when a plan is written. Model: the recommended one to develop the task with. Task numbers never change. When a task is implemented, its row moves to `.claude/TASKS_DONE.md` under the same section heading. Keep rows short.

### 1. Design

| Task | Planned | Effort | Model |
|---|:-:|---|---|
| 1.1 Design interview: the open design questions in `.claude/design.md`. Hardware is finished; left: window manager, applications. | | | Opus |
| 1.2 Roadmap: the milestones, from the answers of 1.1. | | | Opus |

### 2. Hardware bring-up

Small test firmwares that prove each part of the board. None depends on the OS design.

| Task | Planned | Effort | Model |
|---|:-:|---|---|
| 2.4c Bluetooth LE keyboard (Rii RK302): pairing with a typed number, keys, and coming back by itself. Needs Andre there. Plan: `.claude/plans/ble-keyboard.md`. | ✅ | M | Opus |
| 2.4d Wi-Fi and Bluetooth together with the microSD and the video. | | | |
| 2.4e Bluetooth LE mouse, when Andre has one. | | | |
| 2.5b USB: a keyboard and a mouse through a hub on the USB-A port. Needs Andre there. Plan: `.claude/plans/usb-host.md`. | ✅ | M | Opus |
| 2.8a Ethernet alone: a link and data at 100 Mbit/s over a cable to the Raspberry Pi, unplugging, and BOOT after it stops. Needs Andre there for part of it. Plan: `.claude/plans/eth.md`. | ✅ | M | Opus |
| 2.8b Ethernet together with the 960x540 video. After 2.8a. Plan: `.claude/plans/eth-video.md`. | ✅ | M | Opus |
| 2.9b The time survives power-off: with an ML2032 on the battery connector, or a DS3231 module on the Qwiic connector. After 2.9a. | | | |
| 2.10 The I2C connection to the monitor over the VGA connector (DDC, through the level shifter): read its EDID. Needs Andre to wire it, and there at the end. Plan: `.claude/plans/ddc.md`. | ✅ | S | Opus |
| 2.11 The check for a card in the microSD slot: how long it takes with a card and with the slot empty, and with the 960x540 video (`design.md` "Disk"). Needs Andre there to take the card out. | | | |

### 3. PC link and test tools

| Task | Planned | Effort | Model |
|---|:-:|---|---|
| 3.1 Design the PC link's protocol: packets, damaged or lost ones, several requests at once, flow control, sharing the cable with kshell and how the PC opens it. After 2.5a. | | | Opus |
| 3.2 Packet code: portable C that builds packets, separates them from the log text, checks and resends them; tested on the PC with damaged data. After 3.1. | | | |
| 3.3 The serial port's owner on the board: log and packets go out without mixing; what arrives goes to the link or to kshell. After 3.2 and the serial driver (section 5). | | | |
| 3.4 PC tool, basic: open the port, show the log, reset the board, notice a restart. After 3.2. | | | |
| 3.5 Link server: turns the PC's requests into the calls programs use. Also on the emulator, through a local socket. After 3.3 and the kernel's resources (section 7). | | | |
| 3.6 PC tool, commands: copy files, run a program and get its output, screenshot, send keys, restart; only through paths. After 3.4 and 3.5. | | | |
| 3.7 Test runner, on the board or the emulator, grown from 5.1a's; replaces Ace's test tools and updates the texts that name them. After 3.6. | | | |

### 4. Kshell and kshell terminal

| Task | Planned | Effort | Model |
|---|:-:|---|---|
| 4.1b The values of a part: reading, changing, lists, and what looks wrong. After 4.1a. Plan: `.claude/plans/part-values.md`. | ✅ | M | Opus |
| 4.1c The actions of a part, and the first real tables (the emulator's `sound`, `sd`, `network`). After 4.1b. Plan: `.claude/plans/part-actions.md`. | ✅ | M | Opus |
| 4.2a Platform calls for looking inside the kernel: `console_read`, threads, memory, freeze; the first of two crashes is always whole. After 4.1a. Plan: `.claude/plans/kshell-platform.md`. | ✅ | M | Opus |
| 4.2b Pausing the programs. After 4.1a. Plan: `.claude/plans/kshell-pause.md`. | ✅ | S | Opus |
| 4.2c Borrowing devices from their module. After 4.1a. Plan: `.claude/plans/kshell-borrow.md`. | ✅ | S | Opus |
| 4.2d Kshell in the emulator's terminal: typing, history, Tab, `less`, `help`, `log`, `restart`, `exit`. After 4.2a and 4.2b. Plan: `.claude/plans/kshell-terminal.md`. | ✅ | M | Opus |
| 4.2e Kshell on the screen, with the keyboard. After 4.2c and 4.2d. Plan: `.claude/plans/kshell-screen.md`. | ✅ | M | Opus |
| 4.2f Kshell: `show`, `set`, `do`, `check`. After 4.1c and 4.2d. Plan: `.claude/plans/kshell-parts.md`. | ✅ | M | Opus |
| 4.2g Kshell: `ps`, `tasks`, `heap`, `ram`, `wram`. After 4.2d; `ps` is complete only after 7.8. Plan: `.claude/plans/kshell-system.md`. | ✅ | S | Opus |
| 4.2h Kshell after a crash, and when a command is stuck. After 4.2e, 4.2f and 4.2g. Plan: `.claude/plans/kshell-crash.md`. | ✅ | M | Opus |
| 4.2i Kshell on the Nano, over the cable: BOOT, and after a crash. After 4.2h. Plan: `.claude/plans/kshell-nano.md`. | ✅ | S | Opus |
| 4.3 Kshell's commands on resources, `run`, `kill` and the text editor. After 4.2, 7.1, 7.4, 7.5, 7.7 and 7.8. | | | |

### 5. Kernel drivers (ESP32-P4) and interfaces

| Task | Planned | Effort | Model |
|---|:-:|---|---|
| 5.1c Programs on the Nano: load, run, stop even when stuck, catch a crash. Starts with a trial of the stop. After 5.1b and 6.2b. Notes in `design.md` "Platforms". | | | Opus |
| 5.3 Nano: serial driver, with its crash calls. After 5.1b and 5.2b. Plan: `.claude/plans/nano-serial.md`. | ✅ | M | Opus |
| 5.4 Nano: I2C bus, RTC and NVRAM. After 5.1a and 5.2c. | | | |
| 5.5 Nano: screen driver, with paced copies and its crash call if the board can do it. After 5.4. | | | |
| 5.6 Nano: disk driver for the microSD, with its crash calls if the board can do them. After 2.11, 5.1b and 5.2b. | | | |
| 5.7 Nano: keyboard and mouse over USB. After 2.5b, 5.1a and 5.2b. | | | |
| 5.8 Nano: Bluetooth control (the driver `bt`), with keyboard and mouse. After 2.4c and 5.7. | | | |
| 5.9 Nano: sound driver. After 5.4. | | | |
| 5.10 Nano: network and Wi-Fi control, over Wi-Fi and Ethernet. After 2.4d, 2.8b, 5.1a and 5.2c. | | | |

### 6. Emulator and its kernel drivers

| Task | Planned | Effort | Model |
|---|:-:|---|---|
| 6.5 SD card as a PC folder. After 7.1, whose FAT code it replaces. | | | |
| 6.7 `/dev/emulator`: faults for tests (card out and in, power cut, which also loses what wasn't flushed to the card). After 6.4. | | | |
| 6.8 Board speed mode: screen copies and SD card at the board's measured speeds. After the window manager (section 12). | | | |
| 6.9 Rules for two developments at once, with a lock only for the board: working agreement and skills. After 6.3b. | | | Opus |

### 7. Kernel modules

One row per module, in the order to design and build them (not the order of the numbers, which never change). The responsibilities are in `design.md` "The kernel modules". Each module is designed first, in its own `/design`, then planned; `fs`, `ramdisk` and `rom` are already designed.

| Task | Planned | Effort | Model |
|---|:-:|---|---|
| 7.1 fs, the files of the SD card: FatFs, mounting, and the rules for all files. Starts with its header, which must be stable: Andre approves it in the planning. After 6.4. Design: `design.md` "File systems". | | | Opus |
| 7.2 `ramdisk`, the files of `/tmp`, with the same calls and tests as 7.1. | | | |
| 7.3 `rom`, the read-only files of `/rom`: how they are built into the system and read. | | | |
| 7.4 `resolver`: finds which module owns a path. Everything that opens by path needs it. | | | Opus |
| 7.5 `database`: keys and values in memory, JSON and TOML. Before `process`, whose folders and entries are databases. | | | Opus |
| 7.8 `process`: `/proc`, programs, threads, memory, `signals`; what each program has open, locks and waiting. Large: may be designed in parts. After 6.2b, 7.4 and 7.5. | | | Opus |
| 7.6 `ipc`: the streams, blocks, databases and mutexes that programs create, in `/share` and `/proc`. After 7.8. | | | Opus |
| 7.9 `system`: `/dev/clock`, `power`, `random`, `null`, `log`. The simplest devices, so the first to try the way from a program to a device. After 7.8. | | | Opus |
| 7.10 `settings`: `/settings`, its two layers, the secrets, and `/settings/mounts`. After 7.1, 7.3 and 7.5. | | | Opus |
| 7.11 `storage`: `/dev/storage/sd`, the raw card and its details. After 7.1 and 7.8. | | | Opus |
| 7.7 `copy`: copies and moves between places, and their jobs. After 7.1, 7.2 and 7.8. | | | Opus |
| 7.12 `input`: `/dev/keyboard` and `/dev/mouse`. After 7.8. | | | Opus |
| 7.17 `windows`: `/dev/screen` (video mode, framebuffer, palette) and, on top of it and of `input`, the windows: offscreen buffers, z-order, drawing, damage, who gets the input. After 7.8, 7.10 and 7.12. `/dev/screen` can be designed and built first; the windows go with the window manager's design (section 12). Includes the former 7.13. Takes over setting the mode at the start from kshell (4.2e). | | | Opus |
| 7.14 `audio`: `/dev/audio`, mixer, synthesizer, beep. After 7.8 and 7.10. | | | Opus |
| 7.15 `net`: `/net`, connections, names, Wi-Fi. After 6.6c2, 6.6d1, 7.8 and 7.10. | | | Opus |
| 7.16 `bluetooth`: `/dev/bluetooth`, searching and pairing. After 6.6d2, 7.10 and 7.12. | | | Opus |
| 7.18 The module `introspection`: kernel calls with which one program in the GUI, for debugging and testing, reads and changes the values of every driver and module and runs their actions. DECISIONS "The module `introspection`: kernel calls for debugging, not `/kernel`". After 4.1c. | | | Opus |

### 8. POSIX layer

### 9. C compiler and SDK

### 10. Program libraries

### 11. Shell and terminal applications

| Task | Planned | Effort | Model |
|---|:-:|---|---|
| 11.1 `format`: prepares a card as FAT32 or exFAT, through `/dev/storage/sd/data`. After 7.11. | | | |
| 11.2 `repair`: checks a FAT card and frees lost space, through `/dev/storage/sd/data`. exFAT later. After 7.11. | | | |

### 12. Window manager

### 13. Graphical applications
