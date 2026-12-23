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
| 2.2c1 VGA with the 12-bit palette, and its CPU cost with nothing else running (`.claude/plans/vga-palette.md`). | ✅ | M | Opus |
| 2.2c2 The palette under memory load: framebuffer in PSRAM against SRAM, a second palette in a window, writing to flash (`.claude/plans/vga-load.md`). Needs 2.2c1. | ✅ | M | Opus |
| 2.2d 960x540 on Andre's monitor, else 848x480. Needs 2.2c1. | | | |
| 2.3 microSD at 3.3 V together with video (shared supply, LDO 4). | | | |
| 2.4 ESP32-C6: Wi-Fi, and a Bluetooth LE keyboard and mouse. | | | |
| 2.5 USB: the Type-C port at 3 Mbit/s without errors, and a keyboard and a mouse through a hub on the USB-A port (`fsls_only`). | | | |
| 2.6 Sound through the ES8311 and the speaker. | | | |
| 2.8 Ethernet (IP101). Its driver is outside IDF 6: a new dependency to approve. | | | |
| 2.9 The clock: the time survives power-off with an ML2032 on the battery connector. | | | |
