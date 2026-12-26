# Rename the driver `bluetooth` to `bt` (5.11)

**Goal:** the emulator's Bluetooth driver is `bt` everywhere, so that `bluetooth` is free for the module (7.16). No behavior changes.

**Decisions:** DECISIONS "Names of drivers and modules".

**After 6.6d2 is committed.** This plan was written from its unfinished code, so take the real list from the first step. If 6.6d2 already uses `bt`, only check and close the task.

It is the only rename in code. The modules `audio`, `net` and `storage` don't exist yet, so their new names are only in `design.md` and `TASKS.md`, already changed. The other drivers (`sound`, `network`, `sd`, `wifi`...) keep their names.

## What changes

| Now | Becomes |
|---|---|
| `platform/pc/bluetooth.c`, `test/pc/bluetooth.c` | `platform/pc/bt.c`, `test/pc/bt.c` (`git mv`) |
| `.name = "bluetooth"`, the first argument of `log_info` and the others, the name in `thread_create` | `"bt"` |
| `bluetooth_driver` | `bt_driver` |
| `bluetooth_init`, `bluetooth_fail_next_pairing` (`pc.h`) | `bt_init`, `bt_fail_next_pairing` |
| `bluetooth_lock`, `run_bluetooth` (static) | `bt_lock`, `run_bt` |
| `.name = "bluetooth"` of the fake driver in `test/kernel/devices-network.c` | `"bt"` |
| `test/pc/bluetooth.c` in the `Makefile`; `bluetooth.c` in comments of `pc.h` and `input.c` | the new file names |

The files and functions change too, not only the name in the log, because the module will want `bluetooth.c` and `bluetooth_init`, and both are linked into one kernel.

## What stays

- The device type: `kernel/devices/bluetooth.h`, `DEVICE_BLUETOOTH`, `BLUETOOTH_*`, `ERROR_BLUETOOTH_*`, the types `Bluetooth*` and every function of the header (`bluetooth_search`, `bluetooth_paired_event`...). So **no search-and-replace of `bluetooth_`**: replace only the names of the table.
- The device's name, `PC Bluetooth`, and "Bluetooth" as an ordinary word in comments and documents.
- `bringup/`, and what `.claude/` says of the past (`DECISIONS.md`, `TASKS_DONE.md`).

## Steps

1. `git grep -n bluetooth -- Makefile kernel platform test scripts doc .claude/modules` and sort each line into the two lists above.
2. Rename, in one go.
3. `doc/internals/emulator.md`, the section "Bluetooth" that 6.6d2 writes: the driver's name, log lines, functions and file names. `doc/internals/drivers.md` "bluetooth.h" describes the header and stays, unless it names the driver.
4. Code maps of `modules/kernel/drivers.md` and `platform.md`: the file names.
5. Tests, then the commit, with this plan deleted and the task's row moved.

## Tests

No new ones. `make test` and `make test-threads` pass, with `test/pc/bt` among the tests that ran. Then:

- This prints nothing: `git grep -nE 'bluetooth_(driver|init|fail_next_pairing|lock)|run_bluetooth|"bluetooth"|bluetooth\.c|pc/bluetooth' -- Makefile kernel platform test scripts doc .claude/modules`
- `git diff HEAD --stat -- kernel` is empty.

## Open

Nothing.
