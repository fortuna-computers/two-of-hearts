# 4.2f Kshell's commands on parts: `show`, `set`, `do`, `check`

**Goal:** kshell lists the drivers and modules, shows and changes their values, runs their actions, and points at what looks wrong. After 4.1c and 4.2d.

**Decisions:** DECISIONS "Kshell: how it is built (4.2)", "Kshell points at what looks wrong: `check`", and the four entries on parts, values and actions of 2026-12-26. All the work on values is in the functions of 4.1b and 4.1c (`doc/internals/parts.md`): here only words and layout. If something is missing there, add it there, not here.

## Behavior (`kshell/commands-parts.c`, `kshell/check.c`)

- `show`: a line for each part, drivers first: name, state, errors, restarts, last error and when. `sd: working, 40 errors, 40 restarts, last: no answer, 3 min ago`, in columns. A failed one is red and says why, and which driver below caused it.
- `show sound`: each row as `name  value  help`, own rows first; a value that isn't normal is red, with its limit. Rows that can be changed are marked `*`. A list shows its number of items, then one line for each with its fields; over 1,000 it says that it stopped. Then the actions, as `do sound restart`, with arguments and help.
- `show sound.volume`: only that row, with its limits, or the names it accepts.
- `set sound.volume 40`: changes it and prints the new value, read again. Each refusal in words: read-only, outside 0 to 100, not a number, the driver isn't working. `set` with a first word that begins with `/` is 4.3's: say that it doesn't exist yet.
- `do sd restart`, `do PART ACTION ARGUMENTS...`: prints the action's answer, or `ok`, or the error with the answer. `do sd` alone lists its actions.
- An unknown part, value or action: says which word, and what to type to see the list.
- Tab: parts; `PART.` and then its values (for `set`, only those that can be changed); actions; the names of a named or yes/no value.
- `check`: everything that looks wrong, one line each, `part: what`, in red; or `Nothing looks wrong.` It has: what 4.1b's function says of every part; free memory under 1 MB; each stack over 90% used, with the thread's name (stacks of unknown size are skipped). The last two are in `check.c`, as a table of functions, so that 7.8 can add the locks waited for over 5 s.
- `check` runs by itself at the opening, after the title.
- All these commands are marked as working after a crash; the functions of 4.1b and 4.1c refuse by themselves what can't be done then.

## Tests
- `test/kshell/parts.c`, also on the board, with fake parts: every line above, compared whole; every refusal; a part with no rows; an empty list, one with 3 items, one that points to itself; Tab in each position.
- `check`: nothing wrong; one of each kind; two at once. A thread that uses 95% of its stack.
- `test/pc/kshell-parts.c`, with the emulator's own drivers: `set sound.volume 40` and `show sound.volume`; `do sound restart` and then the volume and the counts; `show network` with a connection open.
- `make test`, `make test-threads`.

## Documentation
`doc/user/kshell.md`: the four commands with examples, and what `check` looks at.

## Open
Nothing.
