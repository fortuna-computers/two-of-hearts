# vi

The usual editor of Unix, for files of text. It is [neatvi](https://github.com/aligrudi/neatvi), a small one, with UTF-8,
colors for programs, and commands of the shell inside.

![screenshot: vi with a small program in C, in colors, while text is inserted](img/vi.png)

## Synopsis

```
vi [FILE...]
vi -e [-s] [FILE...]
```

- **`-e`**: without a screen. It reads the commands that follow a `:`, one in each line, from its input.
- **`-s`** is accepted and changes nothing.

## The first keys

`vi` begins in the mode for commands, where each letter is one. The last row shows `N` there, and `I` while text is inserted.
Then come the line, `M` if the file was changed, its name, its number of lines and the column.

| Keys | |
|---|---|
| `i`, `a`, `o` | insert before the cursor, after it, in a new line below |
| Escape, or Ctrl-C | back to the commands |
| arrows, or `h` `j` `k` `l` | move. While inserting, they end that first |
| Home, End, or `0`, `$` | the start and the end of the line |
| Page Up, Page Down | a screen up or down |
| `w`, `b` | the next word, the one before |
| `1G`, `G`, `20G` | the first line, the last, line 20 |
| `x`, `dd`, `D` | delete a character, a line, the rest of the line |
| `yy`, `p` | copy a line; put what was copied or deleted below |
| `u`, Ctrl-R | undo, redo |
| `.` | the last change again |
| `/text`, `n`, `N` | search; the next one, the one before |

A number before a command repeats it: `3dd`. `d`, `c` (change) and `y` (copy) take a movement: `dw`, `c$`, `yG`.

## Files

| Command | |
|---|---|
| `:w`, `:w name` | saves; in another file |
| `:q`, `:q!` | leaves; also without saving |
| `:wq`, `:x` | saves and leaves |
| `:e name` | opens another file |
| `:b`, `:b 1` | lists the open files; goes to one |
| `:n`, `:prev` | the next and the one before, of those named at the start |
| `:r name` | inserts a file below the cursor |
| `:s/old/new/`, `:%s/old/new/g` | replaces in this line; in the whole file, each time it is there |
| `:g/text/d` | deletes the lines that have it |

`:q` refuses while there are changes that weren't saved. A search has extended patterns, as `grep -E`: `(a|b)+`. It ends at
the last line, and doesn't begin again at the first.

## Commands of the shell

They run with [`sh`](sh.md), so they have its syntax, with pipes and files. `%` is the name of the file.

| Command | |
|---|---|
| `:!ls -l` | runs it, shows what it writes, and waits for Enter. The file must be saved |
| `:%!sort` | a filter: the whole file goes through it, and the result takes its place |
| `:2,5!tr a-z A-Z` | the same with some lines. So does `!` with a movement: `!Gsort` |
| `:r !date` | inserts what it writes |
| `:w !wc` | gives it the text |

What one types while a command runs is for the command, and not for `vi`.

**Ctrl-C ends the command**, and `vi` goes on. A filter that was ended, or that failed, has still replaced the text by what it
wrote until then: `u` brings it back.

## Settings

`vi` begins with the commands of the file `.neatvi` in the home folder, one in each line, without the `:`. If the variable
`EXINIT` is set, it has them in place of the file, with `|` between them.

```
set ai
set ts=4
set ic
```

| Option | |
|---|---|
| `ai`, `noai` | a new line begins as far in as the one above |
| `ic` | searches take capital and small letters as the same |
| `ts=4` | the width of a tab |
| `hl`, `nohl` | the colors |
| `hll` | marks the line of the cursor |
| `hist=20` | remembers that many lines of `:`, `/` and `!`; Ctrl-A completes one |
| `aw` | saves by itself before another file is opened |

[Its manual](https://github.com/aligrudi/neatvi/blob/master/README) has all of them, and the rest: windows, colors, tags, keyboards.

## What is different here

- **Left out**: servers for programming languages (`:lsp` and its companions) and `:rk`, which asks a program through a local
  socket. They say so.
- `:make` needs a `make`, which isn't there yet.
- Ctrl-Z does nothing, since a program can't be paused from the keyboard.
- `:m` and `:t`, which move and copy lines, aren't in neatvi: use `:2d` and `:pu`.
- A line of more than 256 characters has no colors (`set lim=`).
- The whole file is in memory: one of 1 MB takes about 5, and 9 after a change in every line.
- When the screen gets another size while text is inserted, that ends, as with Escape.
