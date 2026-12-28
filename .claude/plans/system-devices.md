# `/dev/clock`, `power`, `random` and `null` (7.9b)

Goal: the module `system` with its first four devices, and real dates for files. No program can open them until 7.8; the tests go through the resources.

Decisions: `modules/kernel/system.md`. How a module gives resources: `doc/internals/resolver.md`.

## The module: `kernel/system.c`

`MODULE(system_init)` registers `clock`, `power`, `random` and `null` with `resolver_add`, and the `RtcEvents`. A `Part` named `system` with the values `time` and `trusted`, read-only. Each device is one static `Resource`; its `open` gives `ERROR_FILE_NOT_FOUND` if `inside` isn't "". Nothing here waits.

### clock, a database

| Key | Type | Can be set |
|---|---|---|
| `time` | text, such as `"2026-12-28T12:34:56.789012Z"` | yes |
| `time_us` | whole number, microseconds since 1970 | yes |
| `uptime` | whole number, microseconds since the start (`time_now_us`) | no |
| `trusted` | true or false | no |

- The text with `folder_date_to_text` and `folder_date_from_text` (`kernel/resolver/folder.h`).
- `update` checks everything before it changes anything: unknown key `ERROR_NOT_FOUND`; `uptime` or `trusted` `ERROR_NOT_SUPPORTED`; another type, a text that isn't a date, before 1970 or after 9999, removing or moving a key, or both `time` and `time_us` in one update: `ERROR_BAD_REQUEST`.
- The time is `time_now_us()` plus a difference, kept in an atomic of 64 bits (or under a lock of its own, if the Nano has no such atomic without a library call). Files ask for it with their locks held, so never a driver's call there.
- `added_event` of the RTC reads it once and sets the difference and `trusted`. A set goes to the chip first (`device_begin`, `rtc_set`, `device_end`); if that fails, its error and nothing changes. Without a chip only the difference changes. Either way it is then trusted. If the RTC's driver restarts, it is read again.
- At the start, before any RTC: 2026-01-01 plus the time since the start, not trusted.

### `kernel/clock.h`

- `clock_set(now, minutes_east)` splits: `clock_set_source(now)`, which `system_init` calls, and `clock_set_zone(minutes_east)`, for the time zone (7.10c). Tests that use `clock_set` change with it (`test/pc/files.c`, `card-folder.c`, `fs.c`).
- `test/pc/fs.c:258` and `fat.c:115` expect 2026-01-01 without a clock: that stays so where nobody calls `clock_set_source`.

### power, a stream

- `write`: `restart` or `restart\n`, whole in one write; anything else, `ERROR_BAD_REQUEST`. It creates a thread with a stack of `PC_LINK_WORK_STACK_SIZE` (`platform_limits.h`, 7.27a), as those that restart now have (`kernel/pc-link/requests.c`), which calls `kernel_restart`, and returns. `ERROR_NO_MEMORY` without a thread.
- No `read`: opening only to read is `ERROR_NOT_SUPPORTED`.
- `kernel_restart` (`kernel/stop.c`) lets only the first caller go on; the others sleep for ever. That also covers `pc-link` and kshell.
- Asking the programs to stop and giving them a moment comes with `process` (7.8).

### random and null, streams

- `random`: `read` fills all that was asked with `random_bytes`. Opening with `OPEN_WRITE` is `ERROR_FILE_READ_ONLY`. The Nano's noise source is already on (`platform/nano/system.c`, `nano_init`).
- `null`: `write` takes everything; `read` gives `ERROR_STREAM_END`. If 7.5b hasn't added that error yet, add it at the end of `kernel/error.h`, with its text.

## Tests

`test/kernel/system-devices.c`, for both, through `resolver_open` and `resolver_begin`, as `test/kernel/resource-files.h` does:
- clock: each key; `time` and `time_us` agree; setting each one and reading the other; every refusal above, and that nothing changed after it; `uptime` doesn't jump when the time is set; the listing.
- With a fake RTC: not trusted, then set; a chip that fails to set; one that goes away and comes back; no chip at all.
- A file made in `/tmp` after setting the time has that date.
- power: wrong words are refused. random: two reads of 32 bytes differ, sizes 0, 1 and 100,000. null: a big write, a read.
- `/dev/clock/x` and `/dev/null/x` aren't found.

`test/pc/restart.c` or a new test beside it: a restart through `/dev/power`, two at once, and one together with `kernel_restart`; the time set before is there after it. On the Nano the same restart, as `test/nano/rtc.c` does its own.

`make test-all`.

## Documents

New `doc/internals/system.md` (the four devices); `clock.md` (who sets it, the two functions); `kernel/kernel.h`'s page for `kernel_restart`; the lists in `doc/internals/README.md` and `tree.md`. The Code map of `modules/kernel/system.md`.

## Open

In OPEN_QUESTIONS: the emulator's clock after the PC sleeps.
