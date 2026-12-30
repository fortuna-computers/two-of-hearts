# Parts

Every driver and kernel module as a `Part`, in one list. What it does: `doc/internals/parts.md`. Why it is so: DECISIONS "Parts: one table for kshell and for programs (4.1)" and "Drivers and modules count their errors".

## Code map

| File | What it has |
|---|---|
| `kernel/part.h`, `part.c` | The list, statuses and counts |
| `kernel/value.h`, `value.c` | One value: its row, its limits, to text and back; no parts |
| `kernel/part-values.c` | The parts' tables: checking them, the rows every part has, reading, lists, changing, `part_problems`, `parts_crashed` |
| `kernel/part-actions.c` | The parts' actions: checking the tables, `restart`, arguments from text, running |
| `kernel/part_internal.h` | For `driver.c` and `device.c` too: `parts_lock`, which also covers the drivers' states and devices |
| `kernel/driver.c` | Sets the drivers' statuses, and counts their errors and restarts |
| `kernel/error.h`, `error.c` | The errors and their texts |
| `test/kernel/parts.c` | Modules and the list |
| `test/kernel/drivers.c` | What each kind of fault counts (`COUNTS`) |
| `test/kernel/values.c`, `part-values.c`, `part-values-crashed.c` | The values; the last one after `parts_crashed`, from which there is no way back |
| `test/kernel/part-actions.c` | The actions; those after `parts_crashed` are in `part-values-crashed.c` |
| `platform/pc/sound.c`, `disk.c`, `network.c` | The first real tables of values |
| `test/pc/misuse.c` | Mistakes in a table of values or actions; equal or missing names, registering too late, `part_set_failed` on a driver |

## Decisions

- **2026-12-26, What counts as one error, as built (4.1.1).**
  - A request that takes several restarts to recover counts one error, at its first step. Why: it is one fault. A driver that stops by itself again counts again, since that is a new event.
  - `part_set_failed` counts nothing; a module calls `part_count_error` for that. Why: each function does one thing, and a module may fail because of a driver below, which has counted it already.
- **2026-12-26, The values, as built (4.1.2).**
  - `writable` only for numbers, bools, errors and names. Why: a row doesn't say how large a text's array is, so a text needs `change`.
  - Only numbers have limits; on another type they are a kernel crash. Why: they would silently do nothing.
  - A list item is read with its own results, `ItemStatus`, not an `Error`. Why: no existing error means "the list ended" (one name, one thing).
  - Drivers have no free row `uses`. Why: the name is two pointers away, which a row can't say. `part_problems` names the driver below that failed.
- **2026-12-26, The actions, as built (4.1.3).**
  - At most 8 arguments; more is a kernel crash. Why: they are then on the stack, with no memory to allocate, also after a crash.
  - More mistakes are kernel crashes than planned: an action without a name, and an argument that is a time, has no name, has the name of another, or has a mistake that a value can't have either. Why: such an action could never run, or not as meant.
  - A module may have an action called `restart`. Why: only drivers get theirs for free.
  - The answer to a wrong argument says what it must be, by its type and limits, whatever was wrong with it. Why: one text for each type is enough.
- **2026-12-30, In a row of `Value`, `names` and `item` share their place, and `next` has 16 bits (7.21).** Why: 16 bytes less in each of some 80 rows, for the memory budget. No type uses both, and all who read them look at the type first. The cost: the pointer to the next item must be in the first 64 KB of the item.

## Open

- After a crash, checking that an address is readable before following it (a list, a `VALUE_TEXT_POINTER`) needs a new platform call (4.2).
- A `normal_max` of 0 ("no lost bytes at all") can't be said, since 0 means no limit. Add it when a value needs it.
