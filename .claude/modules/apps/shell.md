# `shell`: our own shell, the first version

`programs/shell/` (11.10), to be put away when `sh` becomes the system's shell (11.13; DECISIONS, 2027-01-02). What it is: `design.md` "Shell"; why it is ours: DECISIONS "The first shell is our own".

## Code map

How it behaves: `doc/user/shell.md`. Each task of 11.10 adds its files.

| File | What it has |
|---|---|
| `programs/shell/shell.h` | Between these files |
| `programs/shell/main.c` | The arguments, reading lines without a terminal, `--command` |
| `programs/shell/typing.c`, `typing.h` | The prompt, and a line typed at it, key by key |
| `programs/shell/complete.c` | Tab: commands, paths, keys of a database |
| `programs/shell/view.c` | Kshell's `view_*` functions, as codes to the output |
| `programs/shell/terminal.c` | The settings of the pty: keys or whole lines, who gets Ctrl-C, the size |
| `programs/shell/full-screen.c` | The keys of `edit` and `more`, from the pty itself, with "stop" and a new size |
| `programs/shell/commands-edit.c`, `commands-more.c` | `edit`: opens and saves what the editor edits; `more`: reads a text for `less.c` |
| `programs/shell/platform.h` | In place of the kernel's, for `kshell/editor.c` |
| `kshell/line.c`, `cable-codes.c`, `editor.c`, `less.c`, `rows.c` | Compiled in: the line and the earlier ones, bytes to keys, the editor, the mode for long output, a text in rows |
| `test/user/shell-edit.py` | The tests of `edit` and `more` |
| `programs/shell/words.c` | A line into commands, its last word for Tab, a word with its quotes, and whether a name fits a pattern. Needs no system |
| `programs/shell/wildcards.c` | The paths that a word stands for, and lists of texts |
| `programs/shell/run.c` | Finding the programs, the files, starting, waiting, the background |
| `programs/shell/commands.c` | The table of the shell's own commands |
| `programs/shell/commands-basic.c` | `cd`, `echo`, `env`, `exit`, `help` |
| `programs/shell/commands-database.c` | `dbget`, `dbset`, `dbremove` |
| `programs/shell/commands-programs.c` | `ps`, `kill` |
| `programs/shell/toml.c` | Reading a database into memory, and writing it as TOML |
| `test/user/shell-database.py`, `test/user/shell-programs.py` | Their tests, on both |
| `programs/shell/paths.c` | What the commands for files share: full paths, the terminal, asking |
| `programs/shell/commands-files.c`, `commands-copy.c`, `commands-text.c` | `ls`, `rm`, `mkdir`; `cp`, `mv`; `cat`, `write` |
| `test/user/shell-files.py` | The tests of the commands for files |
| `test/pc/shell-words.c` | The tests of `words.c`, without the kernel, with GCC's checks of memory |
| `test/pc/shell-typing.c` | Bytes to keys and the line, with the shell's sizes, alone |
| `test/user/shell.py`, `test/programs/shell-child.c` | The rest, on both, and what runs in it. In a pty the test is the terminal |

## Decisions

- **2026-12-31, What a line can have (11.10).** (Andre, Claude's pick.) Words, quotes, `|`, `<`, `>`, `>>`, and also wildcards, `2>` and `&`. Why these: without wildcards many files are a lot of typing; `2>` is small and useful for testing; without `&` only one program runs at a time until there are windows. Rejected: `$NAME` and `&&`, mostly for scripts; the command `env` shows and changes the variables.
- **2026-12-31, The commands have kshell's names and are used as there, but for databases (11.10).** (Andre.) `ls`, `cp`, `mv`, `rm`, `mkdir`, `cd`, `cat`, `write`, `edit`, `ps`, `kill`, `help`, `exit`, and new ones `echo`, `env`, `more`. Databases have `dbget`, `dbset` and `dbremove`, and `cat` is only for text. Why: one thing to learn, and kshell's page already settles the details. The cost: `set` and `unset` of kshell have other names here. Rejected: `cat PATH KEY` for a value (Claude's pick); DOS names.
- **2026-12-31, The small choices of the shell (11.10).** (Claude's picks, Andre agreed.)
  - Its own commands run in a second copy of the shell, except `cd`, `env`, `help` and `exit`. Why: Ctrl-C, pipes, redirection and `&` then work as for any program, and a crash in the editor doesn't end the shell. The cost: a short delay for each, to be measured on the Nano.
  - The shell's own command first, then `PATH`. A name with a `/` is always a file.
  - Wildcards `*` and `?`, in any part of a path. If nothing matches, nothing runs.
  - In the background a program gets no keys. Its number shows at the start, and how it ended before the next prompt. `exit` leaves it running.
  - A result other than 0 shows as a line.
  - `kill` asks, and ends by force 2 s later.
  - `cd` without a path goes to `HOME`, or to `/` if there is none (2027-01-01, with 11.9.3). Why: as in Unix. Kshell goes to `/`, since it has no home.
  - Tab as in kshell, and the last 100 lines, not kept through a restart.
  - Without a terminal it reads lines from its input, without a prompt; `-c LINE` runs one. Why: for the tests.
  - Kshell's `editor.c`, `line.c` and `less.c` are compiled into the shell too. Why: they know little of the kernel.
- **From planning, not discussed** (Claude):
  - `rm` of several paths asks once in a terminal, unless `-f`. Kshell never asks, but it has no wildcards.
  - `cp`, `mv`, `rm`, `mkdir`, `cat` take several paths. Why: wildcards give them.
  - `env -d NAME` removes a variable.
  - On "stop" the shell asks all its children to stop, those in the background too, so that `do init stop` leaves nothing.
- **2027-01-01, As built (11.10.1).** (Claude's, not discussed.)
  - After a program the pty's `lines` and `echo` are put back too, not only before the next one. Why: the prompt reads whole lines from the pty, and after a program that crashed in single keys it read nothing. Since 11.10.2 the prompt reads keys, and they are put to single keys there.
  - What the shell itself says goes to `error`. Why: the output then has only what the programs write.
  - All the commands of a line are found, and its wildcards, before any file is opened. Why: a mistake in the name must not empty the file after `>`.
  - Without a terminal the input is read byte by byte. Why: a program in a script can then read the lines after its own.
  - The result is 1 for a line that can't run, or whose last program crashed or was stopped. Why: -1 and the like could be a program's own, as in the terminal.
  - Each child's end is also taken with `b2h_process_wait`. Why: the library would keep it for as long as the shell runs.
  - `echo` takes 53 ms on the Nano, from Enter to the next prompt, most of it starting the second copy; `cd`, inside the shell, 10 ms.
- **2027-01-01, Typing, as built (11.10.2).** (Claude's, not discussed.)
  - The line is drawn only when no more keys wait. Why: a pasted text would otherwise be drawn for each of its bytes.
  - A row of spaces comes before the prompt. Why: drawing the line begins by erasing its row, which may have the end of an output without a new line; so many spaces go to the next row only if something was there.
  - The input is read byte by byte also here. Why: what comes after Enter may be for the program that the line starts.
  - The pty stays in single keys from the end of a program to the start of the next one, and gets whole lines back when the shell ends. Why: what is typed during `cd` would otherwise show twice.
  - The bytes of keys come from kshell's own code, `cable-codes.c`, in place of a `keys.c` of the shell. Why: that part of `cable.c` needed nothing else.
  - Tab leaves alone a word with a wildcard, and always writes `"`. Why: simple, and a file whose name has a `*` needs quotes anyway.
  - The earlier lines take 100 KB, only in a shell with a prompt. Why: each of its own commands runs in a second copy, which doesn't need them.
- **2027-01-01, As built (11.10.4).** (Claude's, not discussed.)
  - `dbget` has its own TOML writer, `toml.c`. Why: the kernel's doesn't compile by itself, since it needs the kernel's tree of values and `platform.h`. The cost: two writers, and a long text stays on one line.
  - A list alone is written under its name, and a database with a null, or that is a list as a whole, isn't written. Why: a TOML document is an object, and has no null.
  - `dbset` reads the word by kshell's rules, in code of its own. Why: kshell's is inside the kernel's commands.
  - `dbremove` of several keys removes all or none.
  - `kill` says nothing when the program ends in time, and takes several one after the other.
- **2027-01-01, The commands for files, as built (11.10.3).** (Claude's, not discussed.)
  - Replacing is found by trying: the copy runs without `replace`, and only "already exists" leads to the question. Why: the kernel already says what can't be copied, and nothing is looked at twice.
  - Onto itself is found before the question by the paths, with the links at their ends followed. The cost: through a link to a folder in the middle, or in other capitals, `cp` asks and then says `bad request`.
  - A "no", and replacing without a terminal, have the result 1.
  - `cp` says the size by looking at the copy afterwards. Why: the job with the bytes is gone when the call returns.
  - `cat` refuses to copy a file onto itself. Why: it would grow until no room is left.
  - The test of Ctrl-C copies 16,000 small files, and only in the emulator. Why: the emulator copies 20 MB in 25 ms.
- **2027-01-01, `edit` and `more`, as built (11.10.5).** (Claude's, not discussed.)
  - They answer "stop" themselves, while they wait for a key. Why: the screen comes back as it was; the shell's own codes after a program leave the other screen, but the cursor where it was. The cost: a save goes on to its end first.
  - The shell tells its own commands whether they are in front in its terminal (`--command-in-front`). Otherwise `more` copies. Why: `more file &` would take the keys of the prompt, and its input doesn't say that it is in the background.
  - After a save of a `.toml` or `.json` file, `edit` closes it, opens it as a database and opens it again. Why: the line of a mistake, without a reader of TOML in the shell; a file that is open to write can't be opened as a database.
  - A database of a module whose save failed gets a text that is never valid before the close. Why: a close saves, a program can't close without saving, and what was refused must not be tried again.
  - `more` puts a mark of color at each 256 characters. Why: to show a row, `text_show` looks back for the last mark, which with none is the beginning of 1 MB.
