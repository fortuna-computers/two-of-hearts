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
| 2.4f The RK302's signal near and far, and how to keep the Wi-Fi fast with it connected. Plan: `.claude/plans/radio-measure.md`. | Andre | ✅ | ✅ | S | Opus |
| 2.8a Ethernet alone: a link and data at 100 Mbit/s over a cable to the Raspberry Pi, unplugging, and BOOT after it stops. Plan: `.claude/plans/eth.md`. | Andre | ✅ | ✅ | M | Opus |
| 2.8b Ethernet together with the 960x540 video. Plan: `.claude/plans/eth-video.md`. | 2.8a, Andre | ✅ | ✅ | M | Opus |
| 2.9b The time survives power-off: with an ML2032 on the battery connector, or a DS3231 module on the Qwiic connector. | Andre | ✅ | | | |
| 2.11 The check for a card in the microSD slot: how long it takes with a card and with the slot empty, and with the 960x540 video (`design.md` "Disk"). Andre takes the card out. | Andre | ✅ | ✅ | | |

### 3. PC link and test tools

In the order to build them. 3.2a to 3.7a need no resources, so they can come before the rest of section 7.

| Task | Needs | Designed | Planned | Effort | Model |
|---|---|:-:|:-:|---|---|
| 3.7a2 The one test build, on the Nano. Replaces `nano.py`. Plan: `.claude/plans/test-build-nano.md`. | 3.5b, 3.7a1 | ✅ | ✅ | M | Opus |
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
| 5.1c1 Programs on the Nano: load and run, with a stack of the kernel's own for each. Plan: `.claude/plans/programs-nano-load.md`. | 3.7a2 | ✅ | ✅ | L | Opus |
| 5.1c2 Programs on the Nano: a crash ends only the program. Plan: `.claude/plans/programs-nano-crash.md`. | 5.1c1 | ✅ | ✅ | M | Opus |
| 5.1c3 Programs on the Nano: stop, even when stuck, and pause. Starts with a trial of the stop. Plan: `.claude/plans/programs-nano-stop.md`. | 5.1c2 | ✅ | ✅ | M | Opus |
| 5.1d1 Memory protection: a trial on the board, which ends with a report to Andre. Plan: `.claude/plans/protection-trial.md`. | 5.1c3 | ✅ | ✅ | M | Opus |
| 5.1d2 Memory protection for programs on the Nano, if the trial works. Plan: `.claude/plans/protection.md`. | 5.1d1, Andre | ✅ | ✅ | M | Opus |
| 5.4a Nano: the driver `i2c_bus`. Plan: `.claude/plans/i2c-bus.md`. | 3.7a2 | ✅ | ✅ | S | Opus |
| 5.4b Nano: the driver `rtc`, over the chip's own clock. Plan: `.claude/plans/rtc-nano.md`. | 3.7a2 | ✅ | ✅ | S | Opus |
| 5.4c Nano: the driver `nvram`, over IDF's NVS. Plan: `.claude/plans/nvram-nano.md`. | 3.7a2 | ✅ | ✅ | S | Opus |
| 5.5 Nano: screen driver, with paced copies and its crash call if the board can do it. After 5.7c, also tries a USB mouse being plugged in during the video (OPEN_QUESTIONS). | 5.4 | ✅ | | | |
| 5.6 Nano: disk driver for the microSD, with its crash calls if the board can do them. | 2.11 | ✅ | ✅ | | |
| 5.7b Nano: the driver `usb`, alone, also stopped and started. Ends with a report to Andre. Plan: `.claude/plans/usb-driver.md`. | 3.7a2, the hub with keyboard and mouse plugged in | ✅ | ✅ | M | Opus |
| 5.7c Nano: the drivers `usb_keyboard` and `usb_mouse`. Plan: `.claude/plans/usb-input.md`. | 5.7a, 5.7b, Andre | ✅ | ✅ | M | Opus |
| 5.8b Nano: the driver `c6`, alone, also stopped and started. Ends with a report to Andre. Plan: `.claude/plans/c6.md`. | 3.7a2 | ✅ | ✅ | M | Opus |
| 5.8c Nano: the driver `bt`: radio on and off, and search. Plan: `.claude/plans/bt-search.md`. | 5.8a, 5.8b | ✅ | ✅ | M | Opus |
| 5.8d Nano: `bt` pairs, and paired peers come back. Plan: `.claude/plans/bt-pairing.md`. | 5.8c, Andre | ✅ | ✅ | M | Opus |
| 5.8e Nano: the driver `bt_keyboard`. Plan: `.claude/plans/bt-keyboard.md`. | 5.7a, 5.8d, Andre | ✅ | ✅ | M | Opus |
| 5.8f Nano: the driver `bt_mouse`. Plan: `.claude/plans/bt-mouse.md`. | 5.8e, a Bluetooth LE mouse, Andre | ✅ | ✅ | S | Opus |
| 5.9 Nano: the driver `sound`, over I2S and the ES8311, and its action `tone`, also in the emulator. Plan: `.claude/plans/sound-nano.md`. | 5.4a | ✅ | ✅ | M | Opus |
| 5.10a The link to the C6: a trial of stopping and restarting it, also when the C6 is dead. Ends with a report to Andre. Plan: `.claude/plans/c6-restart.md`. | | ✅ | ✅ | S | Opus |
| 5.10b Nano: the driver `network` over lwIP: TCP and UDP. Plan: `.claude/plans/network-lwip.md`. | 3.7a2 | ✅ | ✅ | L | Opus |
| 5.10c Nano: names, ping and interfaces of `network`. Plan: `.claude/plans/network-names.md`. | 5.10b | ✅ | ✅ | M | Opus |
| 5.10d Nano: the drivers `c6` and `wifi`. Plan: `.claude/plans/wifi-driver.md`. | 5.10a, 5.10c | ✅ | ✅ | L | Opus |
| 5.10e The network's speed through the OS, over Wi-Fi. Plan: `.claude/plans/network-speed.md`. | 5.10d | ✅ | ✅ | S | Opus |
| 5.10f Nano: Ethernet, with BOOT working while no cable is in. Plan: `.claude/plans/ethernet-driver.md`. | 2.8b, 5.10c, Andre | ✅ | ✅ | M | Opus |

### 6. Emulator and its kernel drivers

| Task | Needs | Designed | Planned | Effort | Model |
|---|---|:-:|:-:|---|---|
| 6.8 Board speed mode: screen copies and SD card at the board's measured speeds. | the window manager | ✅ | ✅ | | |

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
| 7.21 `i2c`: `/dev/i2c`, the I2C bus for programs. | 5.4, 7.8 | ✅ | | | Opus |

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
