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
| 2.2e Rectangle copies (2D-DMA) and fills (PPA) of 8-bit pixels during the 960x540 video, against the CPU. Plan: `.claude/plans/rect-copy.md`. | ✅ | M | Opus |
| 2.4a ESP32-C6: it answers, and which firmware it runs. Plan: `.claude/plans/c6.md`. Then Andre decides whether to update it. | ✅ | S | Opus |
| 2.4b Wi-Fi: find networks, connect, speed. After 2.4a. | | | |
| 2.4c Bluetooth LE keyboard (Rii RK302). After 2.4a. | | | |
| 2.4d Wi-Fi and Bluetooth together with the microSD and the video. | | | |
| 2.4e Bluetooth LE mouse, when Andre has one. | | | |
| 2.5 USB: the Type-C port at 3 Mbit/s without errors, and a keyboard and a mouse through a hub on the USB-A port (`fsls_only`). | | | |
| 2.6 Sound through the ES8311 and the speaker. | | | |
| 2.8 Ethernet (IP101). Its driver is outside IDF 6: a new dependency to approve. | | | |
| 2.9 The clock: the time survives power-off with an ML2032 on the battery connector. | | | |
