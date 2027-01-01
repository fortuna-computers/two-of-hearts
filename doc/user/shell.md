# shell

Reads lines and runs the programs that they name, with pipes, files and wildcards. It is the first version, simple on
purpose: no variables in a line, and no scripts beyond one line after the other.

![screenshot: lines typed in the shell and what they wrote. The prompt is the folder, a red heart and ">"](img/shell.png)

## Synopsis

```
shell [-c LINE]
```

## Description

It is `/rom/bin/shell`. In [a terminal](terminal.md) it shows a prompt, with the current folder, and waits for a line:

```
/sd/music ♥> play song.mp3
```

Without a terminal it reads lines from its input until the end, without a prompt. With `-c` it runs one line and ends
with its result.

## Typing

At the prompt, much as [in kshell](kshell.md#typing):

![screenshot: names that Tab completed, what it showed, and an earlier line that is being changed](img/shell-typing.png)

| Key | What it does |
|---|---|
| Left, Right, Home, End | move in the line |
| Backspace, Delete | erase a character |
| Ctrl-U, Ctrl-C | erase the line |
| Ctrl-L | empties the screen; the line being typed stays, at the top |
| Ctrl-D | in an empty line, ends the shell |
| Up, Down | the last 100 lines. They are lost when the shell ends |
| Tab | completes the word: a command, a path, or [a key](#keys-of-a-database) |
| Tab again | shows what the word may be |

- A line has at most 1,000 bytes; what is typed after that is ignored. One that is wider than the row moves sideways.
- Of a long folder the prompt shows only the end, in a third of the row: `...music/two words ♥>`.
- What was typed while a program ran, and it didn't read, goes into the next line.
- When a program's text doesn't end with a new line, the prompt comes in the next row.
- A character that takes two columns or none, such as an emoji, shows as `?` while it is typed.

**Tab** looks only at what is before the cursor:

- The first word, also after `|`, is one of [the shell's own commands](#the-shells-own-commands) or a file in the
  folders [of `PATH`](#where-a-command-is-looked-for). With a `/` in it, it is a path. All other words are paths.
- A folder ends in `/`, so that another Tab goes on inside it. What has no other way to go on gets a space.
- A name with spaces or signs gets the quotes: `echo mu`, Tab, `tw`, Tab gives `echo "music/two words/`. The last quote
  comes with the end of the word; after a folder, type it.
- A word with `*` or `?` outside of quotes isn't completed, and names with control characters aren't offered.

### Keys of a database

The word after `dbget`, `dbset` or `dbremove` and a path is a [key](../internals/database.md#keys) of the database there.
One with more inside ends in `/`.

## The line

The first word is the command, and the others are its arguments. Words end at spaces and tabs.

| | |
|---|---|
| `"two words"`, `'two words'` | one word. Nothing inside is special |
| `"a \"b\""` | inside `"`, `\"` is a quote. Any other `\` is an ordinary character |
| `a \| b` | what `a` writes is what `b` reads. At most 16 commands |
| `a < FILE` | `a` reads the file |
| `a > FILE` | its output goes to the file, which is created or emptied |
| `a >> FILE` | the same, at the end of the file |
| `a 2> FILE` | its errors go to the file. Only where a word begins: `a2>b` is `a2 > b` |
| `a &` | runs [in the background](#in-the-background). Only at the end of the line |

- Around these signs no spaces are needed, and a file can be anywhere in its command: `> list.txt echo a`.
- In a pipe, only the first command can have `<`, and only the last one `>`.
- When something is wrong with a line, the shell says what, and nothing of it runs.

**Wildcards**, outside of quotes, in the arguments and in the name of a file:

| | |
|---|---|
| `*` | any characters, also none, but not `/` |
| `?` | one character |

- They work in any part of a path: `music/*/*.mp3`. The paths come sorted, as they were typed: `music/a.mp3`.
- Capitals count. Names that begin with a dot only fit a pattern that begins with one: `.*`.
- If nothing fits, the line doesn't run: `*.mp3: nothing fits`.
- After `<`, `>`, `>>` or `2>` they must fit exactly one file.

## Where a command is looked for

1. With a `/` in it, it is the path of a program: `./game`.
2. One of [the shell's own](#the-shells-own-commands).
3. The folders of the variable `PATH`, with `:` between them, in order. Without the variable, `/rom/bin` and then
   `/sd/bin`.

## How it ended

After a line, if its last command didn't end with 0:

| | |
|---|---|
| `result 3` | it ended by itself, with 3 |
| `crashed, the log says why` | |
| `stopped` | somebody ended it. In a terminal this isn't said of what was in front, since it is nearly always Ctrl-C |

**Ctrl-C** stops all that is in front, and never the shell. After each program the shell puts the terminal back: whole
lines, the colors, the cursor and the normal screen. So also one that crashed leaves it usable.

## In the background

A line with `&` at the end runs while you go on. The shell writes its number, of the last program in a pipe, and how
it ended, before the next prompt:

```
/sd ♥> copy-all &
[14]
/sd ♥> echo a
a
[14] ended
/sd ♥>
```

- In place of `ended` it can be one of [the three above](#how-it-ended), such as `[14] result 3`.
- It gets no keys: without `<`, its input has nothing. What it writes still shows.
- Ctrl-C doesn't reach it. `exit` leaves it running.

## The shell's own commands

| | |
|---|---|
| `cd [PATH]` | goes to a folder. Without a path, to the one in the variable `HOME`, or to `/` |
| `dbget PATH [KEY]` | shows [a database](#databases), or a value of it |
| `dbremove PATH KEY...` | removes values of a database |
| `dbset PATH KEY VALUE` | changes or creates a value of a database |
| `echo [WORDS...]` | writes the words, with one space between them |
| `edit PATH` | [changes a text](#the-editor) in full screen |
| `env` | lists the variables, sorted. The programs get them |
| `env NAME` | shows one |
| `env NAME VALUE` | changes or creates it |
| `env -d NAME` | removes it |
| `exit [RESULT]` | ends the shell, with this result or 0 |
| `help [NAME]` | lists these commands, or says how one is used |
| `kill NUMBER...` | [stops programs](#programs) |
| `more [PATH]` | shows [a long text](#long-output), to move in it |
| `ps [NUMBER]` | lists the programs, or shows one |

And those for [files](#files): `ls`, `cp`, `mv`, `rm`, `mkdir`, `cat` and `write`.

`cd`, `env` and `exit` change the shell only when they are alone in the line. In a pipe, with a file or with `&`, they
run in a copy of the shell, as all the others always do: `env > list.txt` works, and `cd music &` changes nothing.

## Files

The commands have the names of [kshell's](kshell.md#files-and-other-resources) and do much the same. When one of
several paths fails, it says why, as in `rm: old: no such file or folder`, the others go on, and the result is 1.

| | |
|---|---|
| `ls [PATH...]` | shows what is in folders, or the line of what isn't one |
| `cp [-f] FROM... TO` | copies files, and folders with all that is in them |
| `mv [-f] FROM... TO` | moves or renames them |
| `rm [-f] PATH...` | removes files, links and empty folders |
| `mkdir PATH...` | creates folders. The one above must exist |
| `cat [-f] [PATH...]` | writes what is in files and streams |
| `write PATH TEXT` | adds a line to a file, or sends a text to a stream |

`-f` is only recognized as the first argument. A file named `-f` is `./-f`.

**Asking.** In a terminal, `cp`, `mv` and `rm` ask some things, and one key answers: only `y` is a yes. When the
input isn't the terminal, nobody is asked: nothing is replaced without `-f`, and `rm` removes.

### ls

In a terminal, each thing has a line, as in [kshell](kshell.md#files-and-other-resources): its type, size, date, name
in the color of its type, where a link leads, and the marks `executable` and `read only`. An empty folder says
`nothing here`. With several paths, each folder has its name above it.

To a pipe or a file it writes only the names, one on each line, without colors. Of a path that isn't a folder, that is
the path as you typed it.

- A link to a folder shows what is in the folder. Any other link shows itself.

### cp and mv

- If `TO` is a folder, what is copied goes into it, with its own name. With more than one `FROM`, `TO` must be a
  folder.
- If something is there already, they ask: `Replace /tmp/notes.txt? y or n`. Without a terminal they say
  `cp: /tmp/notes.txt exists; cp -f replaces it`. A folder with something in it is never replaced, nor a file by a folder
  or a folder by a file.
- `cp` of a link copies what it leads to, and `mv` moves the link.
- Each `cp` ends with its size, such as `28.6 MB copied`, and each `mv` with `moved`.
- One that takes more than a second shows how far it is, in a terminal:
  `cp: 43%, 12.3 of 28.6 MB. Ctrl-C cancels`.
- **Ctrl-C** leaves nothing of the copy that was being made, and the original is whole.

What is refused, and what a power cut leaves, is in [copy.md](../internals/copy.md).

### rm

It doesn't ask for one path. For more, as with `rm *`, it asks once in a terminal: `Remove 12? y or n`. `-f` doesn't
ask. A folder must be empty, and what is marked `read only` can't be removed. Of a link, what it leads to stays.

### cat

- Without a path it writes its input.
- A stream is read until it ends: `cat /dev/log` goes on until Ctrl-C. **What it takes is gone for the program that
  reads the stream**, unless the stream gives everything to each reader.
- A database that isn't a file says `a database: use dbget`, and a folder `a folder`.
- A terminal only gets text. Of a file that isn't, it says `not text; cat -f shows it anyway`. `-f` shows a `?` for
  each byte that isn't text. In a stream or the input they always show as `?`, and without `-f` a line says so at the
  end. Anything else, such as a pipe or a file, gets all the bytes.
- In a terminal, each message of a stream ends its line, and an empty file says `empty`.

### write

`write notes.txt "buy bread"` adds the line at the end of the file, which is created if it isn't there. To a stream it
sends exactly the text, without a line end, as one message. The text is one argument: with spaces, between quotes. It
says how much it wrote: `10 bytes written`.

## The editor

`edit notes.txt` opens the file in full screen, with the keys of [kshell's editor](kshell.md#the-editor). One just types;
Ctrl-S saves and Ctrl-Q leaves. The last row shows the name, the line and column, `*` if something isn't saved, and the
keys.

![screenshot: a TOML file in the editor, with a change that isn't saved yet](img/shell-edit.png)

- A file that isn't there says `new file`, and is created at the first save. Its folder must exist.
- What can't be changed opens too, and says `read only`.
- It takes text of at most 1 MB. A larger file says `over 1 MB, too long for edit`, and one that isn't text `not text`.
- Ctrl-C does nothing in it. Who asks it to ["stop"](../internals/process.md#signals), such as `kill`, ends it at once:
  what isn't saved is lost, and the result is 1.
- Without a terminal, in a pipe or with `&`, it says `edit needs a terminal`.
- After it the screen is as it was before.

**A [database](#databases) that isn't a file** opens as TOML: `edit /dev/audio/settings`. A save changes only what was
edited, and with a mistake nothing is saved: `not saved: line 12 isn't valid TOML`. One that TOML can't write says
`a database: use dbset`. A file that a program has open as a database is refused in the same way when it has a mistake.
Any other `.toml` or `.json` file is saved, and the last row says so: `saved, but line 12 isn't valid TOML`.

What can go wrong in a save is [as in kshell](kshell.md#the-editor).

## Long output

`more` shows a text that is longer than the screen, a file or what comes in a pipe: `more notes.txt`, `ls /rom/lib | more`.

![screenshot: a page of a long text, with a word that was searched for](img/shell-more.png)

| Key | What it does |
|---|---|
| Up, Down | a row |
| Page Up, Page Down | a page |
| Home, End | the beginning, the end |
| `/`, a text, Enter | searches for it, from the top of the page on |
| `n` | the next one |
| `q`, Esc, Ctrl-C | leaves, and the screen is as it was before |

- A text that fits in the screen stays there, as the output of any command.
- It reads all of the text before it shows any. So of a program that never ends, such as `cat /dev/log | more`, nothing
  shows until Ctrl-C ends both.
- It keeps at most 1 MB, where a tab counts as its spaces. If there was more, the last line says
  `(the rest didn't fit in 1 MB)`. On the Nano so long a text takes 1.7 s to open, and a key near its end 0.2 s.
- What isn't text shows as `?`, also the codes for colors.
- When its output isn't the terminal, in the background, or in a shell without a terminal, it copies the text, as `cat`
  does.

## Databases

A database is what has values under keys: a TOML or JSON file, a folder, the settings, or one that a module has,
such as `/dev/audio/settings`. How a [key](../internals/database.md#keys) is written: `window/width`, `players/0` for the
first item of a list, and `players/-` for a new one at its end. The path needs no `/`: `dbget game.toml` is the file of
the current folder.

```
/sd ♥> dbget game.toml
title = "Hearts"

[window]
width = 80
/sd ♥> dbget game.toml window/width
80
/sd ♥> dbset game.toml window/width 100
window/width is 100
/sd ♥> dbremove game.toml title window
```

**`dbget PATH`** shows all of it as TOML, whatever the file is. Comments aren't shown, and a long text stays on one
line. **`dbget PATH KEY`** shows a value:

- A simple one alone, and a text without quotes, for pipes. A `null` of a JSON file is `null`.
- An object as TOML, as a database of its own.
- A list as TOML with its name, such as `numbers = [1, 2, 3]`, or as `[[players]]` if all its items are objects.

TOML has no `null`, and is never a list as a whole: a database with either isn't shown.

**`dbset PATH KEY VALUE`** changes a value, saves it at once, and shows it as it was read again. It follows the
[rules of kshell's `set`](kshell.md#changing-a-value): a value keeps its type, a new key gets its type from how the
value looks, and the values inside a list or an object are set one by one.

**`dbremove PATH KEY...`** removes values, with all that is inside them, one after the other: after `players/0`, the
second item is the first. All are removed or none. In a folder it does nothing: that is for `rm`.

A file with a mistake isn't changed, and its line is said. So is why something couldn't be saved, such as
`no card to save the settings on`.

## Programs

**`ps`** has a line for each program:

```
number  parent  state        memory        time  name
     1       0  running           -           -  pc-link
    12       1  running      412 KB     3.120 s  shell
```

`parent` is the program that started it, or 0. `-` is something that a part of the kernel, such as `pc-link`, doesn't
have. The state is `running`, `paused` or `ending`.

**`ps 12`** shows one: also its file and libraries, and a line for each of its threads, with its state, processor time,
the most stack it has used, and what it waits for:

```
thread 1   main, waiting, 0.004 s, stack 3120 of 65536 bytes
           waiting for /shared/list
```

**`kill 12 13`** asks each program to ["stop"](../internals/process.md#signals). One that isn't gone 2 s later is ended
by force, which `kill` says, and what it didn't save is lost. A part of the kernel can't be ended: `not supported`.

## Result

| | |
|---|---|
| that of the line | with `-c` |
| that of `exit` | 0 without a number |
| 0 | the input ended ([Ctrl-D](#typing)), or the shell was asked to ["stop"](../internals/process.md#signals): then it asks the same of all that it started |
| 1 | with `-c`: the line couldn't run, or its last command crashed or was stopped. Otherwise: the input can't be read |
| 2 | wrong arguments: `usage: shell [-c LINE]` |

## Examples

```sh
echo *.mp3 > list.txt
ls /sd/music | cat
cp -f *.txt /sd/backup
play intro.wav 2> errors.txt &
/rom/bin/shell -c "env | /sd/bin/count"
```

## Oddities

For who knows the shell of Unix:

- There is no `$NAME`, `&&`, `;`, `2>&1`, `#` or `\` before a space. The command `env` shows and changes variables.
- A pattern that fits nothing is an error, not the pattern itself.
- A line of more than 64 KB isn't run, and the arguments of a program have at most 16 KB, with the variables:
  `echo: too many arguments`.
