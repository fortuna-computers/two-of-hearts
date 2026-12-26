# Parts

Every driver and kernel module as a `Part`, in one list. What it does: `doc/internals/parts.md`. Why it is so: DECISIONS "Parts: one table for kshell and for programs (4.1)" and "Drivers and modules count their errors".

## Code map

| File | What it has |
|---|---|
| `kernel/part.h`, `part.c` | The list, statuses and counts |
| `kernel/part_internal.h` | For `driver.c` and `device.c` too: `parts_lock`, which also covers the drivers' states and devices |
| `kernel/driver.c` | Sets the drivers' statuses, and counts their errors and restarts |
| `kernel/error.h`, `error.c` | The errors and their texts |
| `test/kernel/parts.c` | Modules and the list |
| `test/kernel/drivers.c` | What each kind of fault counts (`COUNTS`) |
| `test/pc/misuse.c` | Equal or missing names, registering too late, `part_set_failed` on a driver |

## Decisions
