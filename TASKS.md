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
| 2.9b The time survives power-off: with an ML2032 on the battery connector, or a DS3231 module on the Qwiic connector. | Andre | ✅ | | | |

### 3. PC link and test tools

In the order to build them. 3.2a to 3.7a need no resources, so they can come before the rest of section 7.

| Task | Needs | Designed | Planned | Effort | Model |
|---|---|:-:|:-:|---|---|
| 3.5c1 `pc-link`: how the calls go in packets, and those for streams and blocks. What the PC opened ends with the link. Decisions of all of 3.5c: `.claude/modules/kernel/pc-link.md`. Plan: `.claude/plans/link-streams.md`. | 3.5a, 7.8e5 | ✅ | ✅ | L | Opus |
| 3.5c2 `pc-link`: databases, waiting, starting programs, copies. Plan: `.claude/plans/link-other-calls.md`. | 3.5c1, 7.7c | ✅ | ✅ | M | Opus |
| 3.5c3 The same in the Python package: files, databases and programs in short lines. Plan: `.claude/plans/link-python.md`. | 3.5c2 | ✅ | ✅ | L | Opus |
| 3.6c1 PC tool: `ls`, `cp`, `rm`. Plan: `.claude/plans/tool-files.md`. | 3.5c3 | ✅ | ✅ | M | Opus |
| 3.6c2 PC tool: `run`, with the program's input, output and result. Plan: `.claude/plans/tool-run.md`. | 3.5c3, 7.6b | ✅ | ✅ | M | Opus |
| 3.6c3 PC tool: `type`, `key`, `mouse`. Plan: `.claude/plans/tool-input.md`. | 3.5c3, 7.12c | ✅ | ✅ | M | Opus |
| 3.6c4 PC tool: screenshots, from `/dev/screen/pixels`. To plan when `/dev/screen` is designed. | 3.5c3, 7.17 | ✅ | | | |
| 3.7b2 Tests that use the system as a user does, from the PC: the way to run them, and the first five. Plan: `.claude/plans/user-tests.md`. | 3.6c2, 3.6c3, 3.7a | ✅ | ✅ | M | Opus |
| 3.7b3 User tests compare pictures; the board does it by itself and sends one only when it is wrong. To plan after 3.6c4. | 3.6c4, 3.7b2 | ✅ | | | |

### 4. Kshell and kshell terminal

| Task | Needs | Designed | Planned | Effort | Model |
|---|---|:-:|:-:|---|---|
| 4.3e Kshell: `cp` and `mv`. Plan: `.claude/plans/kshell-copy.md`. | 4.3b, 4.3d, 7.7b | ✅ | ✅ | S | Opus |
| 4.3f Kshell's editor: the text, the keys and the screen, without files. Plan: `.claude/plans/kshell-editor-text.md`. | | ✅ | ✅ | M | Opus |
| 4.3g Kshell: the command `edit`, for files and databases. Plan: `.claude/plans/kshell-edit.md`. | 4.3b, 4.3c, 4.3f, 7.5c4 | ✅ | ✅ | M | Opus |
| 4.3h Kshell: `date`. Plan: `.claude/plans/kshell-date.md`. | 7.9b | ✅ | ✅ | S | Opus |
| 4.3i Kshell: `ps 12` in detail: what each thread waits for, who holds the lock, what is open, the address in the code; also after a crash. To plan when what it reads is built. | 7.8b5, 7.8c2, 7.8d2 | ✅ | | | Opus |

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
| 7.5c4 A file as text and as a database at once, or mapped. Plan: `.claude/plans/database-files-text.md`. | 7.5b4, 7.5c3 | ✅ | ✅ | M | Opus |
| 7.5d What is open can be described (`id` and `device` too), and a block from an open stream; in the kernel. Plan: `.claude/plans/resource-info.md`. | 7.5b4, 7.5c3 | ✅ | ✅ | M | Opus |
| 7.8a3 `process_start`: a program starts another by its path. Plan: `.claude/plans/process-start.md`. | 7.8a2 | ✅ | ✅ | M | Opus |
| 7.8a4 `/proc`: the numbers, `info`, and ending a program by removing its folder. Plan: `.claude/plans/process-folder.md`. | 7.8a3 | ✅ | ✅ | M | Opus |
| 7.8b1 Handles, and the calls for streams. Plan: `.claude/plans/process-handles.md`. | 7.8a4, 7.5b1 | ✅ | ✅ | L | Opus |
| 7.8b2 Inherited resources: `input`, `output`, `error` and others, by label. Plan: `.claude/plans/process-inherited.md`. | 7.8b1 | ✅ | ✅ | M | Opus |
| 7.8b3 The calls for blocks, and mapping, also with memory protection. Plan: `.claude/plans/process-blocks.md`. | 7.8b2, 7.5b4 | ✅ | ✅ | M | Opus |
| 7.8b4 The calls for databases and folders. Plan: `.claude/plans/process-databases.md`. | 7.8b1, 7.5a4, 7.5a6 | ✅ | ✅ | L | Opus |
| 7.8b5 `res_wait`, `res_flush`, `res_lock`. Plan: `.claude/plans/process-waiting.md`. | 7.8b3, 7.8b4 | ✅ | ✅ | M | Opus |
| 7.8b6 The same for programs: `res_info` and `block_from_stream`. Plan: `.claude/plans/process-info.md`. | 7.5d, 7.8b3, 7.8b4 | ✅ | ✅ | S | Opus |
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
| 7.6a `ipc`: `/shared`, the streams, blocks and databases that programs create, by name. Decisions of all of 7.6: `modules/kernel/ipc.md`. Plan: `.claude/plans/ipc-shared.md`. | 7.5a6, 7.5b3, 7.5b4 | ✅ | ✅ | L | Opus |
| 7.6b `/proc/12/shared` and that of each thread, which end with the program or thread. Plan: `.claude/plans/ipc-programs.md`. | 7.6a, 7.8c2, 7.8d2, 7.8e2 | ✅ | ✅ | M | Opus |
| 7.9b `system`: `/dev/clock`, `power`, `random` and `null`; files get real dates. Plan: `.claude/plans/system-devices.md`. | 7.27a | ✅ | ✅ | M | Opus |
| 7.9c `system`: reading `/dev/log`. Plan: `.claude/plans/log-device.md`. | 7.5b, 7.9a, 7.9b | ✅ | ✅ | S | Opus |
| 7.9d `system`: a program uses the five devices, the first to try the way from a program to a device; writing to `/dev/log`, with the program's name, replaces the call `log`. Plan: `.claude/plans/devices-programs.md`. | 7.8b4, 7.9c | ✅ | ✅ | M | Opus |
| 7.10a `settings`: `/settings` with its two layers, `/rom/settings` and `/sd/settings`. Decisions of all of 7.10: `modules/kernel/settings.md`, and `design.md` "Settings". Plan: `.claude/plans/settings-layers.md`. | 7.5c3 | ✅ | ✅ | L | Opus |
| 7.10b `/settings/secrets`, encrypted on the card with Monocypher. Plan: `.claude/plans/settings-secrets.md`. | 7.10a | ✅ | ✅ | M | Opus |
| 7.10c What kernel modules use to read and save their settings, and the time zone in `system`. Plan: `.claude/plans/settings-modules.md`. | 7.9b, 7.10a | ✅ | ✅ | M | Opus |
| 7.11 `/dev/sd`, in fs: the bytes of the raw card and its details, only to read. Plan: `.claude/plans/raw-card.md`. | 7.5b2 | ✅ | ✅ | M | Opus |
| 7.7a `copy`: copies and moves one file or link between any two places, in the kernel. Decisions of all of 7.7: `modules/kernel/copy.md`. Plan: `.claude/plans/copy-files.md`. | 7.5a4, 7.5b2, 7.27a | ✅ | ✅ | M | Opus |
| 7.7b Whole folders. Plan: `.claude/plans/copy-folders.md`. | 7.7a | ✅ | ✅ | M | Opus |
| 7.7c `file_copy` and `file_move` for programs, and `/proc/12/jobs`. Plan: `.claude/plans/copy-jobs.md`. | 7.7b, 7.8b4 | ✅ | ✅ | M | Opus |
| 7.12a `input`: nine keyboard layouts, with dead keys, from the graphics card. Decisions of all of 7.12: `modules/kernel/input.md`. Plan: `.claude/plans/input-layouts.md`. | | ✅ | ✅ | M | Opus |
| 7.12b `input`: `/dev/keyboard/events`, also written by the PC (3.8). Plan: `.claude/plans/input-keyboard.md`. | 7.12a | ✅ | ✅ | L | Opus |
| 7.12c `input`: `/dev/mouse/events`, also written by the PC, with positions. Plan: `.claude/plans/input-mouse.md`. | 7.12b | ✅ | ✅ | M | Opus |
| 7.12d `input`: the settings of the keyboard and the mouse, kept through restarts. Plan: `.claude/plans/input-settings.md`. | 7.10c, 7.12c | ✅ | ✅ | S | Opus |
| 7.12e Kshell uses the layout chosen in `input`. Plan: `.claude/plans/input-kshell.md`. | 7.12b | ✅ | ✅ | S | Opus |
| 7.28 Media keys (volume and others): from the drivers of keyboards, USB and Bluetooth, to `/dev/keyboard/events`. Postponed (`modules/kernel/input.md` "No media keys for now"). | Andre, 5.7c, 5.8e, 7.12b | ✅ | | | Opus |
| 7.17 `windows`: `/dev/screen` (video mode, framebuffer, palette) and, on top of it and of `input`, the windows: offscreen buffers, z-order, drawing, damage, who gets the input. `/dev/screen` can be designed and built first; the windows go with the window manager's design (section 12). Includes the former 7.13. Takes over setting the mode at the start from kshell (4.2e). A program that draws straight to the screen stays paused in kshell's `run` (`design.md` "Kshell"). First settle "Video on another board" (`modules/kernel/video.md`, open questions). | 7.8, 7.10, 7.12 | | | | Opus |
| 7.14a `audio`: the synthesizer, AdLib's with noise, and its speed on the board. Decisions of all of 7.14: `modules/kernel/audio.md`. Plan: `.claude/plans/audio-synthesizer.md`. | | ✅ | ✅ | M | Opus |
| 7.14b `audio`: MIDI messages, and Freedoom's 128 instruments and drums. Plan: `.claude/plans/audio-midi.md`. | 7.14a | ✅ | ✅ | M | Opus |
| 7.14c `audio`: `/dev/audio/data`, samples as WAV, and the mixer. Plan: `.claude/plans/audio-samples.md`. | 7.14a | ✅ | ✅ | L | Opus |
| 7.14d `audio`: `/dev/audio/midi`, and the most notes that fit. Plan: `.claude/plans/audio-notes.md`. | 7.14b, 7.14c | ✅ | ✅ | M | Opus |
| 7.14e `audio`: `/dev/audio/settings`, with the volume kept through restarts. Plan: `.claude/plans/audio-settings.md`. | 7.10c, 7.14d | ✅ | ✅ | S | Opus |
| 7.15a The resolver's `opened`: opens that take long, with a time limit. Decisions of all of 7.15: `modules/kernel/net.md`. Plan: `.claude/plans/net-opened.md`. |  | ✅ | ✅ | S | Opus |
| 7.15b `net`: TCP connections, by `/net/tcp/example.com:80`, listed in `/net/tcp/connections`. Plan: `.claude/plans/net-tcp.md`. | 7.15a | ✅ | ✅ | L | Opus |
| 7.15c `net`: connections that programs create, their options, and TCP servers. Plan: `.claude/plans/net-servers.md`. | 7.15b | ✅ | ✅ | M | Opus |
| 7.15d `net`: UDP, clients and servers. Plan: `.claude/plans/net-udp.md`. | 7.15c | ✅ | ✅ | M | Opus |
| 7.15e `net`: `/net/names` and `/net/ping`. Plan: `.claude/plans/net-names.md`. | 7.15b | ✅ | ✅ | M | Opus |
| 7.15f `net`: `/net/interfaces`, `/net/settings`, and the driver's call for the computer's name. Plan: `.claude/plans/net-interfaces.md`. | 7.10c, 7.15b | ✅ | ✅ | M | Opus |
| 7.15g1 `net`: Wi-Fi: `nearby`, joining by adding to `known`, and trying again. Plan: `.claude/plans/net-wifi.md`. | 7.15f | ✅ | ✅ | L | Opus |
| 7.15g2 `net`: known networks saved in `/settings/secrets`, with fixed addresses. Plan: `.claude/plans/net-wifi-known.md`. | 7.10b, 7.15g1 | ✅ | ✅ | M | Opus |
| 7.15h `net`: the clock from the internet. Plan: `.claude/plans/net-clock.md`. | 7.9b, 7.15d, 7.15f | ✅ | ✅ | M | Opus |
| 7.15i Kshell: `wifi` and `ping`. Plan: `.claude/plans/net-kshell.md`. | 4.3b, 7.15e, 7.15g2 | ✅ | ✅ | M | Opus |
| 7.15j `net` on the Nano, over real Wi-Fi, and from a program. Plan: `.claude/plans/net-nano.md`. | 5.10d, 7.8b5, 7.15c, 7.15d, 7.15e, 7.15h, 7.15i | ✅ | ✅ | M | Opus |
| 7.29 `net`: the computer also answers to `two-of-hearts.local` (mDNS), for routers that don't pass its name on. Needs messages to a group in the driver `network`. | 7.15 | | | | Opus |
| 7.16a `bluetooth`: `/dev/bluetooth/paired`, kept in the NVRAM, and its settings. Decisions of all of 7.16: `modules/kernel/bluetooth.md`. Plan: `.claude/plans/bluetooth-paired.md`. | 7.10b, 7.10c | ✅ | ✅ | M | Opus |
| 7.16b `bluetooth`: `nearby`, and pairing by adding to `paired`. Plan: `.claude/plans/bluetooth-pairing.md`. | 7.12b, 7.16a | ✅ | ✅ | M | Opus |
| 7.16c `bluetooth`: a computer that starts without a keyboard searches for one. Plan: `.claude/plans/bluetooth-first-keyboard.md`. | 7.16b | ✅ | ✅ | M | Opus |
| 7.16d Kshell: `pair`, and what it shows when opened without a keyboard. Plan: `.claude/plans/kshell-pair.md`. | 4.3b, 7.16c | ✅ | ✅ | M | Opus |
| 7.16e The same on the Nano, with the RK302: paired after BOOT without any keyboard, held close and 1 m away; back after a restart, awake and asleep; forgotten. Settles how strong "close" is (OPEN_QUESTIONS). | 5.8e, 7.16d, Andre | ✅ | ✅ | S | Opus |
| 7.16f The message of `/dev/bluetooth/first_keyboard` on the screen, without kshell. | 7.16c, 7.17 | ✅ | | | Opus |
| 7.21 `i2c`: `/dev/i2c`, the I2C bus for programs. Decisions: `modules/kernel/i2c.md`. Plan: `.claude/plans/i2c.md`. | | ✅ | ✅ | M | Opus |

### 8. POSIX layer

| Task | Needs | Designed | Planned | Effort | Model |
|---|---|:-:|:-:|---|---|
| 8.1 Trial of `vfork` followed by `exec`: whether the library can do it alone, with `process_start`; ends with a report to Andre. Dropped if it doesn't work. Plan: `.claude/plans/vfork-trial.md`. | 7.8b2, 7.8c1 | ✅ | ✅ | M | Opus |
| 8.2 The standard C library for programs (`printf`, `malloc`, `strlen`, `qsort`, ...). musl's headers, and its functions for what doesn't need the OS. `modules/kernel/posix.md` "Where the library comes from". To settle: what it shares with 9.1. | 7.8 | | | | Opus |
| 8.3 The POSIX library for ported software: files, processes, signals, threads, sockets, terminals: our own functions on the kernel's calls, behind musl's headers. `modules/kernel/posix.md`. | 8.1, 8.2 | | | | Opus |
| 8.4 The shell tools of POSIX (`ls`, `grep`, `sed`, ...): which ones, and from where. | 8.3 | | | | Opus |

### 9. C compiler and SDK

| Task | Needs | Designed | Planned | Effort | Model |
|---|---|:-:|:-:|---|---|
| 9.1 Our own C library, for the programs written for this system: what `unistd.h` and its companions do in POSIX, but simpler. Large. Notes: `design.md` "Our C library". Includes reading a setting with a default (DECISIONS "A program gives its defaults in its code"). | 7.8 | | | | Opus |
| 9.2 Trial of vcc (https://github.com/sergev/vcc) as the compiler on the board: on the PC, whether it builds, the memory it uses for a large file, whether it reads the headers of the C library, how much work `double` in software is, and where an assembler and a linker come from. Ends with a report to Andre, who chooses between it and tcc. Notes: `design.md` "Programs". | | ✅ | | | Opus |

### 10. Program libraries

| Task | Needs | Designed | Planned | Effort | Model |
|---|---|:-:|:-:|---|---|
| 10.1 Sound for programs: `beep()`, and the MIDI message that hands over an instrument (`.claude/modules/kernel/audio.md`). | 7.14 | ✅ | | | |

### 11. Shell and terminal applications

| Task | Needs | Designed | Planned | Effort | Model |
|---|---|:-:|:-:|---|---|
| 11.1a `format`, the formatting code: writes an empty FAT32 or exFAT on a card's sectors, tested on images. Plan: `.claude/plans/format.md`. | | ✅ | ✅ | S | Opus |
| 11.1b `format`, the command of kshell: asks, ends the OS, formats the card. `modules/apps/format.md`. | 11.1a | ✅ | | | |
| 11.2 `repair`, a command of kshell: checks a FAT card and frees lost space. exFAT later, with its half-written names (`modules/kernel/fs.md`). It ends the OS as `format` does (`modules/apps/format.md`). | | ✅ | | | |
| 11.3 `play`, a shell program that plays WAV, MP3 and `.mid` files. The MP3 decoder is a new library: ask Andre. | 7.14, 10.1 | | | | |
| 11.4 Lua interpreter. | | | | | |
| 11.5 Teal programming language (Lua with types). | 11.4 | | | | |
| 11.6 git. | | | | | |

### 12. Window manager

### 13. Graphical applications
