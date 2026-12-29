# Kshell: `date` (4.3h)

Goal: `date` shows the date and time, and sets them. After 7.9b (`/dev/clock`).

Decisions: `modules/kernel/kshell.md` "The commands on resources (4.3)"; `modules/kernel/system.md`.

## The command (in `kshell/commands-basic.c`)

- `date`: reads `time_us` and `trusted` of `/dev/clock` with `db_open`: `2026-12-28 14:30:05`, in the time zone of `clock_minutes_east`. If it isn't trusted, a second line: `nobody has set it since the start`.
- `date 2026-12-28 14:30`, also with `:05`: turns it into UTC, sets `time_us`, flushes, and shows the time again. The usage is `[DATE] [TIME]`; one word alone gets the usage.
- From and to text with `folder_date_from_text` and `folder_date_to_text` (`kernel/resolver/folder.h`), putting the `T` and `Z` that they want. A day that doesn't exist, or a year that the module refuses: `not a date; such as 2026-12-28 14:30`.
- Not after a crash.

## Tests

`test/pc/kshell-basic.c`, new, or in `kshell-system.c`: shown, set and shown, with zones of 0, -180 and +330 minutes, where the day changes too; `2026-02-30`, one word, letters; the clock's chip refuses. `make test-all`.

## Documents

`doc/user/kshell.md`: the list, and a line on the time zone. Code map if there is a new file.
