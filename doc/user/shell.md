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
One with more inside ends in `/`. These commands themselves come later.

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
| `echo [WORDS...]` | writes the words, with one space between them |
| `env` | lists the variables, sorted. The programs get them |
| `env NAME` | shows one |
| `env NAME VALUE` | changes or creates it |
| `env -d NAME` | removes it |
| `exit [RESULT]` | ends the shell, with this result or 0 |
| `help [NAME]` | lists these commands, or says how one is used |

`cd`, `env` and `exit` change the shell only when they are alone in the line. In a pipe, with a file or with `&`, they
run in a copy of the shell, as `echo` always does: `env > list.txt` works, and `cd music &` changes nothing.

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
play intro.wav 2> errors.txt &
/rom/bin/shell -c "env | /sd/bin/count"
```

## Oddities

For who knows the shell of Unix:

- There is no `$NAME`, `&&`, `;`, `2>&1`, `#` or `\` before a space. The command `env` shows and changes variables.
- A pattern that fits nothing is an error, not the pattern itself.
- A line of more than 64 KB isn't run, and the arguments of a program have at most 16 KB, with the variables:
  `echo: too many arguments`.
