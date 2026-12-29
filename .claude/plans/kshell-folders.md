# Kshell: `cd`, `ls`, and Tab with paths (4.3a)

Goal: kshell has a current folder, lists folders, and completes paths. Everything it needs is built (7.4, 7.5a).

Decisions: `modules/kernel/kshell.md` "The commands on resources (4.3)"; `design.md` "Kshell".

## Paths (`kshell/path.c`, in `internal.h`)

```c
#define PATH_BYTES 1024 /* with the zero, as in the resolver */

/* From a word to a whole path, from the current folder. False, after printing why: too long. */
bool path_of(const char *word, char path[PATH_BYTES]);
const char *path_folder(void);            /* "/" at first */

/* For KshellCommand.complete: what is in the folder of this word. */
const char *complete_path(const char *word, unsigned n);
```

- `path_of` only joins the two and takes out `.`, `..` and empty names, as text. So `cd ..` from inside a link goes back to where one came from. The resolver does the same with a whole path (`kernel/resolver/paths.c`, `add_names`), but gives no function for it: ask for none, this is short.
- Local variables stay small: paths are static. These commands run only in `kshell-work`, one at a time.
- They don't work after a crash (`after_crash` false), so they may allocate memory; free it before the end.

## Commands (`kshell/commands-folders.c`)

- **`cd [PATH]`**: opens it with `db_open`, to check that it is a folder, then keeps the clean path. Without a path, `/`. An error leaves it where it was. A database isn't a folder: look at the resource's type as `paths_find` does, with `resolver_open` and `resolver_begin`.
- The prompt: `kshell> ` in `/`, else `kshell /sd/music> `. `/` stays as it was because the tests and `scripts/pc_link/board_tests.py` look for `kshell> `. A folder longer than a third of the screen's width shows its end, after `...`. It stays between openings. If the folder is gone, the commands' errors say so; nothing changes by itself.
- **`ls [PATH]`**: `db_keys_start`, `db_keys_next` and `db_keys_enter`, all into a list on the heap, sorted by name with a sort of its own (`qsort` may allocate: `kshell.md`, 4.2g). A line each:

```
folder                             2026-12-28 14:30  music
file            4,182,016          2026-12-28 14:31  song.mp3   read only
link                               2026-12-28 14:31  best       -> /sd/music/best
stream                                               events
```

  - The date in the time zone of `clock_minutes_east`. What a thing doesn't have stays empty. `executable` as `read only`. Control characters in names as `?`.
  - On anything that isn't a folder: its own line, from the list of the folder it is in. An empty folder: `nothing here`.
  - What fails for one name, such as one that was removed meanwhile, leaves only its details empty.

## Tab (`command.c`, `kshell.c`)

- `command_complete` and `command_list` run in the other thread when the kernel is alive, by `run_in_other_thread`, since a folder may get stuck. After a crash, as now, in this one; `complete_path` then gives NULL.
- `complete_path` keeps its `Keys` open from `n` = 0 until it returns NULL; `n` = 0 closes what was left. Both callers go on until NULL. It gives only names that begin as the word does, with what was typed before the last `/`, and `/` after a folder. `next_candidate` compares again, without harm.
- A candidate that ends in `/` gets no space, as those in `.`; document it at `complete` in `internal.h`.
- **Quotes**: `read_tab` now also takes a last word with quotes, closed or not. If the result has a space or a `"`, the whole word is written again between quotes, with `\"`; the closing quote only when the word is complete, so not after a folder. Replaces "Tab leaves words with quotes alone" (`kshell.md`, 4.2d): mark it there.
- If the new line doesn't fit in `LINE_BYTES`, nothing changes.

## Tests

- `test/kshell/path.c`: joining, `..` above `/`, `//`, 1,023 and 1,024 bytes.
- `test/kshell/command.c`: completing with a table of its own: spaces, a quote in a name, a folder, an open quote, in the middle of the line, one that doesn't fit, several with a common beginning that ends in a space.
- `test/pc/kshell-folders.c` (as `kshell-system.c`, with `PRINTS`), on `/tmp`: `cd` to a folder, a file, a missing one, through a link and `..`; the prompt; `ls` of `/`, `/dev`, an empty folder, a file, a link that leads nowhere, 1,000 names, more than fits in the output. No leaks.
- `test/pc/kshell.c`: Tab typed by a user, twice; `cd`, `exit`, open again: same prompt.
- `test/kshell/stack.c`: the commands that work after a crash still need less than its limit. Check `KSHELL_WORK_STACK_SIZE` of `test/small/platform_limits.h` with `ls` and Tab, since the resolver has two paths of 1 KB on the stack.
- `make test-all`; the Nano only by the board tests that exist.

## Documents

`doc/user/kshell.md`: a section "Files and other resources" (current folder, `ls`), "Typing", the list of commands. `doc/internals/kernel-kshell.md`: "Adding a command" (`complete`, `/`), which thread runs Tab. Code map in `kshell.md`.
