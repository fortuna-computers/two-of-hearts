# `pc-link`: databases, waiting, programs and copies (3.5c2)

Goal: the rest of the calls that the PC has. After 3.5c1 and 7.7c. (7.8c1, for `ends_with_parent`, is done by then.)

Decisions: as in 3.5c1. The format and where each thing goes: `doc/internals/pc-link.md` "Requests". Each call is a line in `signatures.c` and a function in `resource-calls.c`; if that file passes about 400 lines, divide it by group, as `calls-*.c`.

## The calls

The numbers are those of `calls.h`. If 7.8b4 made one call for all the gets and one for all the sets, the same here, and `db_get` gives `n`, `d` and `t` together, with only that of the type filled in.

| Call | Arguments > results |
|---|---|
| `db_open` | `tnn` > `nn` (handle, `bad_line`) |
| `db_close` | `n` > |
| `db_get_type` | `nt` > `n` |
| get | `ntn` (handle, key, type) > `ndtn` (whole number or `bool`, decimal, text, `needed`) |
| set, all types, empty list and object | `ntnndt` (handle, key, type, number, decimal, text) > |
| `db_remove`, `db_undo` | `nt` >, `n` > |
| `db_get_comment`, `db_set_comment` | `nt` > `tn`; `ntnt` (the `n`: 0 removes it) > |
| `db_move` | `ntntn` > |
| `db_keys_start` | `nt` > `n` |
| `db_keys_next` | `n` > `tnndtn` (name, type, number, decimal, text, `needed`) |
| `db_keys_enter`, `db_keys_end` | `n` > `n`, `n` > |
| `db_subscribe` | `nt` > `n` (a stream) |
| `res_wait` | `NNn` (handles, wanted, limit) > `N` (ready) |
| `res_flush` | `n` > `n` (`bad_line`) |
| `process_start` | `tTTtTNn` (path, `args`, `env`, folder, labels, handles, `ends_with_parent`) > `n` |
| `file_copy`, `file_move` | `ttn` > |

- The texts of gets and of `db_keys_next` have room for `PC_TEXT_MAX`, 3,800 bytes, so that the answer always fits with a name of 255. A longer one gives the usual error and `needed`; the PC then reads the database as text. A longer one to set doesn't fit in the request. OPEN_QUESTIONS.
- `process_start`: `process_start_from` (7.8a3) with `pc-link`'s number. Labels and handles must be as many. Description and lists are freed before the answer.
- `file_copy` runs as a job of `pc-link`. The end of the link cancels it.
- `res_lock`, `res_unlock`: `ERROR_NOT_SUPPORTED`, on purpose.

## Tests

`test/pc/pc-link.c` and, on both, `test/kernel/` for what needs no PC side:

- Every call once with each type, `INT64_MIN`, `NaN`, a text of 3,800 bytes and one more; every error with results.
- `/tmp` with 1,000 files, all listed; two `Keys` at once.
- `res_wait` on three streams; with 0 and a long limit when the link ends: over at once.
- A program with arguments, `env` and an inherited stream; `ended` read in `/proc/N/signals`; one with and one without `ends_with_parent` when the link ends: "stop", then by force after 2 s; the other goes on, with parent 0.
- The link ends during `process_start` and during a copy: no program and no half file stay. 100 rounds; `make test-threads`.

## Documents

`doc/internals/pc-link.md`: the table of calls, and those that the PC doesn't have, with why. Code map.
