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
| 2.12 The C6 stops dividing the radio's time, so that the Wi-Fi stays fast with a Bluetooth keyboard. Plan: `.claude/plans/c6-no-slices.md`. | Andre | ✅ | ✅ | S | Opus |
| 2.9b The time survives power-off: with an ML2032 on the battery connector, or a DS3231 module on the Qwiic connector. | Andre | ✅ | | | |

### 3. PC link and test tools

In the order to build them. 3.2a to 3.7a need no resources, so they can come before the rest of section 7.

| Task | Needs | Designed | Planned | Effort | Model |
|---|---|:-:|:-:|---|---|
| 3.5c `pc-link`: the calls for resources, by path. What the PC opened or started ends with the link. | 3.5a, 7.4, 7.5, 7.8 | ✅ | | | Opus |
| 3.9 `pc-link` uses less memory: the memory of a request (8.3 KB) is taken when it arrives and freed after its answer, instead of 32 kept from the start (265 KB). (DECISIONS "Memory limits belong to the platform".) | | ✅ | | | Opus |
| 3.6c PC tool: copies files, runs a program and gets its output, takes screenshots, sends keys and mouse events. Only the last two need 7.12 and 7.17. | 3.5c, 7.8, 7.12, 7.17 | ✅ | | | |
| 3.7b Tests that use the system as a user does, step by step from the PC. Replaces Ace's test tools and updates the texts that name them. | 3.5c, 3.6c, 3.7a, 7.8, 7.12, 7.17 | ✅ | | | |

### 4. Kshell and kshell terminal

| Task | Needs | Designed | Planned | Effort | Model |
|---|---|:-:|:-:|---|---|
| 4.3 Kshell's commands on resources, `run`, `kill` and the text editor, which keeps the text open from reading to saving (`modules/kernel/resolver.md`, 7.5c). | 7.4, 7.5, 7.7, 7.8 | ✅ | | | |

### 5. Kernel drivers (ESP32-P4) and interfaces

| Task | Needs | Designed | Planned | Effort | Model |
|---|---|:-:|:-:|---|---|
| 5.5 Nano: screen driver, with paced copies and its crash call if the board can do it. After 5.7c, also tries a USB mouse being plugged in during the video (OPEN_QUESTIONS). First settle "Video on another board" (`modules/kernel/video.md`, open questions). | what gives while the network receives (OPEN_QUESTIONS), 5.4 | ✅ | | | |
| 5.7c Nano: the drivers `usb_keyboard` and `usb_mouse`. Plan: `.claude/plans/usb-input.md`. | 5.7a, 5.7b, Andre | ✅ | ✅ | M | Opus |
| 5.8c Nano: the driver `bt`: radio on and off, and search. Plan: `.claude/plans/bt-search.md`. | 5.8a, 5.8b | ✅ | ✅ | M | Opus |
| 5.8d Nano: `bt` pairs, and paired peers come back. Plan: `.claude/plans/bt-pairing.md`. | 5.8c, Andre | ✅ | ✅ | M | Opus |
| 5.8e Nano: the driver `bt_keyboard`. Plan: `.claude/plans/bt-keyboard.md`. | 5.7a, 5.8d, Andre | ✅ | ✅ | M | Opus |
| 5.8f Nano: the driver `bt_mouse`. Plan: `.claude/plans/bt-mouse.md`. | 5.8e, a Bluetooth LE mouse, Andre | ✅ | ✅ | S | Opus |
| 5.10b Nano: the driver `network` over lwIP: TCP and UDP. Plan: `.claude/plans/network-lwip.md`. | 3.7a2 | ✅ | ✅ | L | Opus |
| 5.10c Nano: names, ping and interfaces of `network`. Plan: `.claude/plans/network-names.md`. | 5.10b | ✅ | ✅ | M | Opus |
| 5.10d Nano: the driver `wifi`. Plan: `.claude/plans/wifi-driver.md`. | 5.8b, 5.10c | ✅ | ✅ | M | Opus |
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
| 7.27 Memory limits by platform: the sizes of buffers and stacks, and the memory kept free, come from a file in each platform's folder. The Nano and the PC keep today's values. Best before the rest of 7.5 and 7.8, whose plans add more limits. (DECISIONS "Memory limits belong to the platform".) | | ✅ | | | Opus |
| 7.5a2 TOML text, with comments. Plan: `.claude/plans/database-toml.md`. | 7.5a1 | ✅ | ✅ | M | Opus |
| 7.5a3 The `db_` calls, on databases of modules and folders. Plan: `.claude/plans/database-calls.md`. | 7.5a1 | ✅ | ✅ | M | Opus |
| 7.5a4 Going through a database, and `db_move`. Plan: `.claude/plans/database-keys.md`. | 7.5a3 | ✅ | ✅ | M | Opus |
| 7.5a5 `replace` and `name` of files, in fs, `ramdisk` and `rom`. Plan: `.claude/plans/file-replace.md`. | | ✅ | ✅ | M | Opus |
| 7.5a6 Files as databases, shared and saved. Plan: `.claude/plans/database-files.md`. | 7.5a2, 7.5a4, 7.5a5 | ✅ | ✅ | M | Opus |
| 7.5b1 Streams of modules, and waiting: `stream_open`, reading, writing, `resolver_ready`, `stream_wait`. Plan: `.claude/plans/streams-modules.md`. | | ✅ | ✅ | M | Opus |
| 7.5b2 Files as streams and blocks. Plan: `.claude/plans/files-as-streams.md`. | 7.5b1 | ✅ | ✅ | M | Opus |
| 7.5b3 Streams in memory, pipes included. Plan: `.claude/plans/streams-memory.md`. | 7.5b1 | ✅ | ✅ | M | Opus |
| 7.5b4 Blocks in memory, and mapping, also of files. Plan: `.claude/plans/blocks-memory.md`. | 7.5b2 | ✅ | ✅ | M | Opus |
| 7.5c1 Hearing of changes in a database: `db_subscribe`, `resolver_changed`. Plan: `.claude/plans/database-subscribe.md`. | 7.5a6, 7.5b1 | ✅ | ✅ | M | Opus |
| 7.5c2 Folders tell of files created and closed in them, in fs and `ramdisk`. Plan: `.claude/plans/folder-changes.md`. | 7.5c1 | ✅ | ✅ | S | Opus |
| 7.5c3 Databases of modules as text, read and saved. Plan: `.claude/plans/database-text.md`. | 7.5a6, 7.5b2, 7.5c1 | ✅ | ✅ | M | Opus |
| 7.5c4 A file as text and as a database at once, or mapped. Plan: `.claude/plans/database-files-text.md`. | 7.5b4, 7.5c3 | ✅ | ✅ | M | Opus |
| 7.8a1 `process` absorbs the list of programs: names and places only. Decisions of all of 7.8: `modules/kernel/process.md`. Plan: `.claude/plans/process-list.md`. | | ✅ | ✅ | M | Opus |
| 7.8a2 Arguments, `env` and `folder` in a program's memory from the start. Plan: `.claude/plans/process-start-memory.md`. | 7.8a1 | ✅ | ✅ | M | Opus |
| 7.8a3 `process_start`: a program starts another by its path. Plan: `.claude/plans/process-start.md`. | 7.8a2 | ✅ | ✅ | M | Opus |
| 7.8a4 `/proc`: the numbers, `info`, and ending a program by removing its folder. Plan: `.claude/plans/process-folder.md`. | 7.8a3 | ✅ | ✅ | M | Opus |
| 7.8b1 Handles, and the calls for streams. Plan: `.claude/plans/process-handles.md`. | 7.8a4, 7.5b1 | ✅ | ✅ | L | Opus |
| 7.8b2 Inherited resources: `input`, `output`, `error` and others, by label. Plan: `.claude/plans/process-inherited.md`. | 7.8b1 | ✅ | ✅ | M | Opus |
| 7.8b3 The calls for blocks, and mapping, also with memory protection. Plan: `.claude/plans/process-blocks.md`. | 7.8b2, 7.5b4 | ✅ | ✅ | M | Opus |
| 7.8b4 The calls for databases and folders. Plan: `.claude/plans/process-databases.md`. | 7.8b1, 7.5a4, 7.5a6 | ✅ | ✅ | L | Opus |
| 7.8b5 `res_wait`, `res_flush`, `res_lock`. Plan: `.claude/plans/process-waiting.md`. | 7.8b3, 7.8b4 | ✅ | ✅ | M | Opus |
| 7.8c1 `signals`: "stop", how children ended, `ends_with_parent`; programs can save before the computer stops. Plan: `.claude/plans/process-signals.md`. | 7.8b2, 7.5b3 | ✅ | ✅ | M | Opus |
| 7.8c2 Pausing one program: `/proc/12/pause`. Plan: `.claude/plans/process-pause.md`. | 7.8c1 | ✅ | ✅ | S | Opus |
| 7.8c3 Registered names, and `settings`: priority and limit of memory. Plan: `.claude/plans/process-names.md`. | 7.8a4 | ✅ | ✅ | M | Opus |
| 7.8d1 Several threads in one program, in both platforms. Plan: `.claude/plans/threads-platform.md`. | 7.8b3 | ✅ | ✅ | M | Opus |
| 7.8d2 `thread_start`, and `/proc/12/threads`. Plan: `.claude/plans/threads.md`. | 7.8d1, 7.8b5, 7.8c3 | ✅ | ✅ | L | Opus |
| 7.8e1 `memory_more`. Plan: `.claude/plans/memory-more.md`. | 7.8b3, 7.8c3 | ✅ | ✅ | S | Opus |
| 7.8e2 `process_replace`. Plan: `.claude/plans/process-replace.md`. | 7.8c1, 7.8d2 | ✅ | ✅ | M | Opus |
| 7.8e3 Trial: interrupting the main thread, on both platforms; ends with a report to Andre. Plan: `.claude/plans/interrupt-trial.md`. | 7.8d2 | ✅ | ✅ | M | Opus |
| 7.8e4 A function that runs when `signals` gets a message, in the middle of the main thread (`modules/kernel/posix.md` 3). To plan after the trial. | 7.8c1, 7.8e3 | ✅ | |  | Opus |
| 7.8e5 `pc-link` in `/proc`. Plan: `.claude/plans/process-pc-link.md`. | 7.8b5, 7.8c2, 7.8c3 | ✅ | ✅ | S | Opus |
| 7.6 `ipc`: the streams, blocks, databases and mutexes that programs create, in `/share` and `/proc`. | 7.8 | ✅ | | | Opus |
| 7.9a The log writes only to memory, and a thread sends it to the cable. Plan: `.claude/plans/log-thread.md`. | | ✅ | ✅ | M | Opus |
| 7.9b `system`: `/dev/clock`, `power`, `random` and `null`; files get real dates. Plan: `.claude/plans/system-devices.md`. | | ✅ | ✅ | M | Opus |
| 7.9c `system`: reading `/dev/log`. Plan: `.claude/plans/log-device.md`. | 7.5b, 7.9a, 7.9b | ✅ | ✅ | S | Opus |
| 7.9d `system`: a program uses the five devices, the first to try the way from a program to a device; writing to `/dev/log`, with the program's name, replaces the call `log`. Decisions: `modules/kernel/system.md`. | 7.8, 7.9c | ✅ | | | Opus |
| 7.10a `settings`: `/settings` with its two layers, `/rom/settings` and `/sd/settings`. Decisions of all of 7.10: `modules/kernel/settings.md`, and `design.md` "Settings". Plan: `.claude/plans/settings-layers.md`. | 7.5c3 | ✅ | ✅ | L | Opus |
| 7.10b `/settings/secrets`, encrypted on the card with Monocypher. Plan: `.claude/plans/settings-secrets.md`. | 7.10a | ✅ | ✅ | M | Opus |
| 7.10c What kernel modules use to read and save their settings, and the time zone in `system`. Plan: `.claude/plans/settings-modules.md`. | 7.9b, 7.10a | ✅ | ✅ | M | Opus |
| 7.26 `/mounts`: the database of fs with the mounted cards; removing or adding an entry unmounts or mounts (`design.md` "File systems"). First settle what it shows for a PC folder (OPEN_QUESTIONS). | 7.5 | | | | |
| 7.11 `storage`: `/dev/sd`, the raw card and its details. | 7.8 | ✅ | | | Opus |
| 7.7 `copy`: copies and moves between places, and their jobs. | 7.8 | ✅ | | | Opus |
| 7.12 `input`: `/dev/keyboard` and `/dev/mouse`, also written by the PC (3.8), with positions for the mouse. | 7.8 | ✅ | | | Opus |
| 7.17 `windows`: `/dev/screen` (video mode, framebuffer, palette) and, on top of it and of `input`, the windows: offscreen buffers, z-order, drawing, damage, who gets the input. `/dev/screen` can be designed and built first; the windows go with the window manager's design (section 12). Includes the former 7.13. Takes over setting the mode at the start from kshell (4.2e). First settle "Video on another board" (`modules/kernel/video.md`, open questions). | 7.8, 7.10, 7.12 | | | | Opus |
| 7.14 `audio`: `/dev/audio`, mixer, synthesizer, beep. | 7.8, 7.10 | | | | Opus |
| 7.15 `net`: `/net`, connections, names, Wi-Fi. | 7.8, 7.10 | | | | Opus |
| 7.16 `bluetooth`: `/dev/bluetooth`, searching and pairing. | 7.10, 7.12 | ✅ | | | Opus |
| 7.21 `i2c`: `/dev/i2c`, the I2C bus for programs. | 5.4, 7.8 | ✅ | | | Opus |

### 8. POSIX layer

| Task | Needs | Designed | Planned | Effort | Model |
|---|---|:-:|:-:|---|---|
| 8.1 Early test of `vfork` followed by `exec`: whether the library can do it alone, with `process_start`. Dropped if it doesn't work (DECISIONS "`vfork` next to spawn"). | 7.8 | ✅ | | | |

### 9. C compiler and SDK

| Task | Needs | Designed | Planned | Effort | Model |
|---|---|:-:|:-:|---|---|
| 9.1 Our own C library, for the programs written for this system: what `unistd.h` and its companions do in POSIX, but simpler. Large. Notes: `design.md` "Our C library". Includes reading a setting with a default (DECISIONS "A program gives its defaults in its code"). | 7.8 | | | | Opus |

### 10. Program libraries

### 11. Shell and terminal applications

| Task | Needs | Designed | Planned | Effort | Model |
|---|---|:-:|:-:|---|---|
| 11.1a `format`, the formatting code: writes an empty FAT32 or exFAT on a card's sectors, tested on images. Plan: `.claude/plans/format.md`. | | ✅ | ✅ | S | Opus |
| 11.1b `format`, the program: opens `/dev/sd/data`, unmounts and mounts the card, talks to the user. | 11.1a, 7.26, 7.11, the C library of our programs | ✅ | | | |
| 11.2 `repair`: checks a FAT card and frees lost space, through `/dev/sd/data`. exFAT later, with its half-written names (`modules/kernel/fs.md`). | 7.26, 7.11, the C library of our programs | ✅ | | | |

### 12. Window manager

### 13. Graphical applications
