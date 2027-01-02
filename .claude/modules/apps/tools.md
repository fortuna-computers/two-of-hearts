# The shell tools

`ls`, `grep`, `sed` and the others of `/rom/bin` (8.4). Why sbase, and what comes from elsewhere: `modules/kernel/posix.md` "The shell tools come from sbase (8.4)" and "The shell tools, from planning (8.4)".

## Code map

What they do: `doc/user/tools.md`. How they are built and tested: `doc/internals/rom.md` "The tools".

| File | |
|---|---|
| `programs/tools.mk` | The names, the files and the flags. The rules are in the `Makefile`, beside those of `/rom/bin` |
| `programs/tools/port.h` | What comes before each file of others: `PATH_MAX`, and where `bc.library` is |
| `programs/tools/*.c` | Our own small ones, one file each (`OWN_TOOLS`); `common.c` and `common.h` are what they share |
| `third_party/sbase/` | sbase, with our changes marked `Two of Hearts:`, listed below |
| `programs/db/` | `db`, our own: `db.c` the commands, `values.c` reading and setting a value, `toml.c` writing TOML. The last two began as copies of the shell's, which go with it (11.13) |
| `test/user/db.py` | Its tests; the board has one |
| `third_party/neatvi/` | `vi`, with our changes marked the same way; its `README.md` lists them |
| `programs/tools/vi-without-lsp.c` | What `vi` calls of its parts that are left out |
| `programs/gzip/gzip.c` | `gzip` and `gunzip` |
| `third_party/zlib/` | zlib, unchanged, inside `gzip` |
| `rom/bin/` | Links: `[` to `test`, `gunzip` to `gzip` |
| `test/user/tools.py` | The tables of command lines, compared with Linux, what depends on the computer, and the board's smoke test |
| `test/user/tools-files.py` | The same for `cp`, `mv`, `find`, `xargs` and `tar`, in an emulator of its own |
| `test/user/tools-gzip.py` | `gzip`, `gunzip` and `tar -z`, against Python's `gzip` and Linux's `tar` |
| `test/user/own-tools.py` | The tests of our own small ones, in the emulator |
| `test/user/vi.py` | `vi` in the program `terminal`: typing, keys, `:!`, filters, Ctrl-C, a new size |
| `test/tools-linux.c` | Linked into the tools that the PC runs: UTF-8, as here |

Our changes in sbase:

| File | |
|---|---|
| `od.c` | `-t x1` reads the size |
| `find.c`, `xargs.c`, `time.c`, `setsid.c` | `vfork`. `find` and `xargs` count the arguments as our kernel does |
| `bc.y` | `dc` is the child, `bc` waits for it. `bc.c` is made of it |
| `tar.c` | `vfork`, waits for the filter and fails with it; no `mknod` |
| `ls.c` | colors; the paths of `-R` in `malloc` |
| `libutil/cp.c` | the paths in `malloc`, no `mknod`, no folder into itself |
| `libutil/fnck.c` | its two `stat`s aren't on the stack of each level |

## Decisions

- **2027-01-02, sbase, as built (8.4.1).** (Claude.) Sizes and times: `reports/8.4.1.md`.
  - The lines of a table run as one script on each side. Why: a start from the PC takes ten times as long as one from `sh`: 12 s in place of 57. The cost: a line that ends the script, such as one with `exit`, can't be in a table.
  - The tools for the PC's Linux call `setlocale`, in `test/tools-linux.c`. Why: here text is always UTF-8, and glibc without it takes each byte for a character. Rejected: a list of lines that differ, which would test less.
  - `text.1` and `math.1` are linked with `--as-needed`, as `core.1`. Why: a tool then loads only what it uses.
  - What sbase itself does badly stays (OPEN_QUESTIONS), but for `od -t x1`. Why: fewer changes to make again with a new version.
- **2027-01-02, The tools of sbase that start others or copy, as built (8.4.2).** (Claude.) Sizes, stack and times: `reports/8.4.2.md`.
  - `cp` refuses to copy a folder into itself. Why: upstream goes on until the path is too long, which on the Nano overflows the stack, and `rm -r` can't remove what it leaves.
  - `xargs` and `find` count an address for each argument, as the kernel does in its 16 KB. Why: with many short names the start failed.
  - `bc` gives 1 after a mistake in what it read, and otherwise the result of `dc`. Why: upstream only `dc`'s could be seen, as it was the parent.
  - `tar` leaves out the devices and pipes of an archive, goes on, and ends with 1. Why: the rest of the archive is still good.
  - `cp`, `mv`, `find`, `xargs` and `tar` are tested in a file of their own. Why: each file has its emulator, so the two run at the same time, and together they came near the limit of time on a busy PC.
- **2027-01-02, `db`, as built (8.4.4).** (Claude.) Size: `reports/8.4.4.md`. What it does: `doc/user/db.md`.
  - `db watch` also subscribes to the folder that has the file, and opens the database again only when that tells. Why: who watches a file isn't told when it is removed, or when another takes its name. The cost: a change of the file's marks shows the same values again, and through a link it notices neither.
  - It opens the new database before closing the old one. Why: with the last close of a changed file its folder tells of it, and it would hear itself.
  - In `db watch`, a key that isn't there at the start is as one that went away. What TOML can't write ends it, as in `db get`.
  - Values are read again if their type or size changed between two calls. Why: it reads while others write.
  - In `db list`, a database that is a single value, or empty, is one line without a key. Why: there is none to write.
- **2027-01-02, `gzip`, as built (8.4.5).** (Claude.) Size and times: `reports/8.4.5.md`.
  - The new file also gets the marks of the old one, "read-only" and "executable", as GNU's. Why: otherwise a program would come back as one that can't be run.
  - Ctrl-C, "stop" and `SIGHUP` remove the half-written file. Why: it would look like a good one, and block the next try.
  - `-f` passes on what isn't compressed only with `-c`, as GNU's. Why: Ace's `gunzip -f` would rename any file that ends with `.gz`.
  - zlib's checksum has one small table in place of five (`Z_TESTW=0`), and only what `gzip` uses of zlib is linked. Why: the flash: 4.5 KB less, and no slower on the Nano.
- **2027-01-02, Our own small tools, as built (8.4.3).** (Claude.) Sizes: `reports/8.4.3.md`.
  - `file` finds the mark of our programs and libraries through the ELF table of segments, beyond the 4 KB that it looks at. Why: the Nano's linker writes it after the code. Only the board showed that, so its smoke test has a line for it.
  - `stat` shows all that the folder tells of a thing, in its order. Why: a new value then shows by itself.
  - `base64 -d` refuses a text that ends without its `=`, after writing what it had decoded. Why: it may have been cut.
  - A reader that had enough, as `head`, gives the result 1, without a message. Why: not all was written, and nobody needs to hear of it.
- **2027-01-02, `vi`, as built (8.4.6).** (Claude.) Sizes, times and what was found: `reports/8.4.6.md`. The changes in the sources: `third_party/neatvi/README.md`.
  - A command of `:!` or a filter has no group of its own: it is in the terminal's `foreground`, and `vi` ignores that Ctrl-C. Why: no program knows the children of another's, so with a group only `sh` ended, and `vi` waited for the rest.
  - When a command writes no more, `vi` looks every 20 ms whether it has ended. Why: our `poll` never says that nobody reads a pipe any more, and `:r !` waited for a key.
  - It writes to a filter with `O_NONBLOCK`. Why: with a large text both waited for each other.
  - It uses the terminal's second screen. Why: what was there comes back at the end, as the plan asks.
  - A key such as Page Up in a prompt ends it, and the rest of its code is thrown away. Why: its `~` would change a letter.
  - Without its terminal it ends. Why: here no signal says so, and it asked for keys for ever.
  - `test/user/vi.py` is only for the emulator. Why: the board's time; it has a line of `ex`.
