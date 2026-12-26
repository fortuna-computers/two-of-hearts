# Parts

Every driver and kernel module as a `Part`, in one list. What it does: `doc/internals/parts.md`. Why it is so: DECISIONS "Parts: one table for kshell and for programs (4.1)" and "Drivers and modules count their errors".

## Code map

| File | What it has |
|---|---|
| `kernel/part.h`, `part.c` | The list, statuses and counts |
| `kernel/value.h`, `value.c` | One value: its row, its limits, to text and back; no parts |
| `kernel/part-values.c` | The parts' tables: checking them, the rows every part has, reading, lists, changing, `part_problems`, `parts_crashed` |
| `kernel/part_internal.h` | For `driver.c` and `device.c` too: `parts_lock`, which also covers the drivers' states and devices |
| `kernel/driver.c` | Sets the drivers' statuses, and counts their errors and restarts |
| `kernel/error.h`, `error.c` | The errors and their texts |
| `test/kernel/parts.c` | Modules and the list |
| `test/kernel/drivers.c` | What each kind of fault counts (`COUNTS`) |
| `test/kernel/values.c`, `part-values.c`, `part-values-crashed.c` | The values; the last one after `parts_crashed`, from which there is no way back |
| `test/pc/misuse.c` | Mistakes in a table of values; equal or missing names, registering too late, `part_set_failed` on a driver |

## Decisions

- **2026-12-26, What counts as one error, as built (4.1a).**
  - A request that takes several restarts to recover counts one error, at its first step. Why: it is one fault. A driver that stops by itself again counts again, since that is a new event.
  - `part_set_failed` counts nothing; a module calls `part_count_error` for that. Why: each function does one thing, and a module may fail because of a driver below, which has counted it already.
