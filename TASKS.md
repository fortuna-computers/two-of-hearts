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
| 2.4b1 Update the C6's firmware to 3.1.0 over SDIO, with Wi-Fi and Bluetooth. Plan: `.claude/plans/c6-update.md`. | ✅ | S | Opus |
| 2.4b2 Wi-Fi: find networks, connect, speed. After 2.4b1; Andre first writes the network's name and password in a file. Plan: `.claude/plans/wifi.md`. | ✅ | M | Opus |
| 2.4c Bluetooth LE keyboard (Rii RK302). After 2.4b1. | | | |
| 2.4d Wi-Fi and Bluetooth together with the microSD and the video. | | | |
| 2.4e Bluetooth LE mouse, when Andre has one. | | | |
| 2.5a The Type-C port at 3 Mbit/s without errors, and faster flashing. Plan: `.claude/plans/serial.md`. | ✅ | M | Opus |
| 2.5b USB: a keyboard and a mouse through a hub on the USB-A port. Needs Andre there. Plan: `.claude/plans/usb-host.md`. | ✅ | M | Opus |
| 2.6a Sound through the ES8311 and the speaker, and which clock it uses. Needs Andre's ears at the end. Plan: `.claude/plans/sound.md`. | ✅ | M | Opus |
| 2.6b Sound together with the 960x540 video and the microSD. After 2.6a. Plan: `.claude/plans/sound-video.md`. | ✅ | M | Opus |
| 2.8a Ethernet alone: a link and data at 100 Mbit/s over a cable to the Raspberry Pi, unplugging, and BOOT after it stops. Needs Andre there for part of it. Plan: `.claude/plans/eth.md`. | ✅ | M | Opus |
| 2.8b Ethernet together with the 960x540 video. After 2.8a. Plan: `.claude/plans/eth-video.md`. | ✅ | M | Opus |
| 2.9a The clock without a cell: does it keep counting while the reset line is low? Plan: `.claude/plans/clock-reset.md`. Then Andre decides 2.9b. | ✅ | S | Opus |
| 2.9b The time survives power-off: with an ML2032 on the battery connector, or a DS3231 module on the Qwiic connector. After 2.9a. | | | |
| 2.10 The I2C connection to the monitor over the VGA connector (DDC, through the level shifter): read its EDID. Needs Andre to wire it, and there at the end. Plan: `.claude/plans/ddc.md`. | ✅ | S | Opus |

### 3. PC link and test tools

| Task | Planned | Effort | Model |
|---|:-:|---|---|
| 3.1 Design the PC link's protocol: packets, damaged or lost ones, several requests at once, flow control, sharing the cable with kshell and how the PC opens it. After 2.5a. | | | Opus |
| 3.2 Packet code: portable C that builds packets, separates them from the log text, checks and resends them; tested on the PC with damaged data. After 3.1. | | | |
| 3.3 The serial port's owner on the board: log and packets go out without mixing; what arrives goes to the link or to kshell. After 3.2 and the serial driver (section 5). | | | |
| 3.4 PC tool, basic: open the port, show the log, reset the board, notice a restart. After 3.2. | | | |
| 3.5 Link server: turns the PC's requests into the calls programs use. Also on the emulator, through a local socket. After 3.3 and the kernel's resources (section 7). | | | |
| 3.6 PC tool, commands: copy files, run a program and get its output, screenshot, send keys, restart; only through paths. After 3.4 and 3.5. | | | |
| 3.7 Test runner, on the board or the emulator; replaces Ace's test tools and updates the texts that name them. After 3.6. | | | |

### 4. Kshell and kshell terminal

| Task | Planned | Effort | Model |
|---|:-:|---|---|

### 5. Kernel drivers (ESP32-P4) and interfaces

| Task | Planned | Effort | Model |
|---|:-:|---|---|

### 6. Emulator and its kernel drivers

| Task | Planned | Effort | Model |
|---|:-:|---|---|

### 7. Kernel modules

| Task | Planned | Effort | Model |
|---|:-:|---|---|

### 8. POSIX layer

| Task | Planned | Effort | Model |
|---|:-:|---|---|

### 9. C compiler and SDK

| Task | Planned | Effort | Model |
|---|:-:|---|---|

### 10. Program libraries

| Task | Planned | Effort | Model |
|---|:-:|---|---|

### 11. Shell and terminal applications

| Task | Planned | Effort | Model |
|---|:-:|---|---|

### 12. Window manager

| Task | Planned | Effort | Model |
|---|:-:|---|---|

### 13. Graphical applications

| Task | Planned | Effort | Model |
|---|:-:|---|---|
