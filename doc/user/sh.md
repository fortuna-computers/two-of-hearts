# sh

The small Unix shell that ported programs call, with `system()`, `popen()` or a script that begins with `#!/bin/sh`. It
is the one of Ace of Clubs. The computer starts into [another one](shell.md), but one can type in this one too, and so get
a shell like those of Unix.

![screenshot: sh opened from the other shell, with a pipe, a job in the background, Ctrl-C and Tab](img/sh.png)

## Synopsis

```
sh -c COMMAND [NAME [ARG...]]
sh FILE [ARG...]
sh
```

## Description

It is `/rom/bin/sh`, and so also `/bin/sh`. It runs one line after the other:

- **`-c`**: those of COMMAND. NAME is `$0`, and the ARGs are `$1`, `$2`...
- **FILE**: those of the file, a script. FILE is `$0`. A name without `/` that isn't in the current folder is looked for in
  `PATH`.
- **Alone**: those of its input. A program that it starts reads what comes after its own line. If the input is
  [a terminal](terminal.md), there are a prompt and keys to edit the line: [below](#typing).

It ends with the result of the last command, or at `exit`.

**Commands.** A command is a program's name and its arguments. A name with a `/` is a path. Any other is looked for only in the
folders of `PATH`, by default `/rom/bin:/sd/bin`, and never in the current one. The file must have the mark `executable`.
A script with the mark, whose first line is `#!` and a program, is run by that program.

| Syntax | Meaning |
|---|---|
| `a "b c" 'd e' f\ g` | quotes and `\` keep spaces; `"..."` expands `$`, `'...'` doesn't |
| `a \| b` | what `a` writes is what `b` reads |
| `< file`, `> file`, `>> file` | the input, the output, the output at the end of the file |
| `2> file`, `2>> file`, `N< file` | the same for another number: a digit from 0 to 2 right before the sign |
| `N>&M`, `N<&M`, `>&2` | N becomes a copy of M, each from 0 to 2; `>&2` is `1>&2` |
| `a; b` | one after the other |
| `a &` | in the background |
| `NAME=value` | sets a variable, which the programs started later get too |
| `$NAME`, `${NAME}`, `$?` | a variable, the last result |
| `$0` to `$9`, `${10}`, `$#`, `$@`, `$*` | the arguments of the script, or of `-c` |
| `# text` | a comment |

**Files** are opened from left to right, after the pipe. So `prog >f 2>&1` sends both to `f`, and `prog 2>&1 >f` only the
output. With `prog >f 2>f` the two write over each other.

**In the background** the first program reads nothing, unless it has a `<`. `sh` writes the program's number, such as `[12]`,
and before the next line whether it has ended: `[12] done  prog`. When `sh` ends, it goes on.

In a terminal it writes this right before the next prompt.

**Its own commands**: `cd [DIR]`, `pwd`, `exit [CODE]`, `shift [N]`, `set`, `unset NAME...`, `jobs`, `alias [NAME=TEXT]`,
`unalias NAME...`. They can't be in a pipe, have a file or run in the background.

**Aliases**: after `alias NAME=TEXT`, from the next line on, TEXT takes the place of NAME where a command begins. It may
have arguments, pipes and `;`. At most 32.

## Typing

Type `sh` in the shell. `exit`, or Ctrl-D in an empty line, goes back. To have it in place of the shell
[at the start](settings.md#what-opens-at-the-start), `dbset /settings/init program "/rom/bin/terminal /rom/bin/sh"`.

| Key | What it does |
|---|---|
| Left, Right, Home, End, Ctrl-A, Ctrl-E | move in the line |
| Backspace, Delete | erase a character |
| Ctrl-U, Ctrl-K | erase what is before the cursor, or from it on |
| Ctrl-C | erases the line |
| Up, Down | the last 32 lines |
| Tab | completes the word: [below](#tab) |
| Ctrl-L | empties the screen |
| Ctrl-D | in an empty line, ends `sh`, with the last result. Otherwise as Delete |

**While a program runs**, the keys are its own, and Ctrl-C ends it, with all those of its pipe. What is in the background
goes on. If it leaves the terminal changed, such as without echo after a crash, `sh` puts it back.

**The prompt** is the variable `PS1`: `\w` is the current folder, `\$` a `$` and `\\` a backslash. By default `\w$ `.

```
/home$ PS1='[\w] '
[/home]
```

### Tab

The first word of a command becomes one of its own commands, or a program in the folders of `PATH`. Any other becomes a
file or folder. With several it completes what they share; then a second Tab shows them all, up to 64. Names that begin
with a dot come only after a dot. A word with quotes, `\` or `$` is left as it is.

### The start file

`.shrc`, in the folder of the variable `HOME`, runs before the first prompt, as if its lines were typed. Without the
file, or without `HOME`, nothing happens. Here it has aliases and the prompt, for example:

```sh
alias p='play -q'
PS1='\w> '
```

- A line with an error is told, with the file and its number, and the next one runs.
- `exit`, or Ctrl-C in a program, leaves the rest of the file out, and the prompt comes.
- It runs only in a terminal: not with `-c`, nor for a script.

## Results

| | |
|---|---|
| 2 | something is wrong with the line, which then doesn't run; the next ones do |
| 126 | the file is there, and can't be run |
| 127 | not found; also when a library of the program, or the program that a script names, is missing. [The log](kshell.md) says which |
| 130 | ended by Ctrl-C |
| 139 | crashed: `Segmentation fault` |
| 143 | stopped by another program, also by force: `Terminated` |

In a pipe, only the last program's result counts.

## Limits

A line has at most 4,094 bytes and 8 pipes (`a; b & c` are three), each of at most 8 commands. A command has at most 256 words
and 8 files. Of what is in the background, 8 are followed; a ninth runs, and its end isn't told.

## Examples

```sh
sh -c 'echo $1 | cat > /tmp/name' sh Ada
```

A script, `/tmp/greet`:

```sh
#!/bin/sh
NAME="Two of Hearts"
echo "$NAME greets $# people: $*"
echo "done" >&2
exit 3
```

## Oddities

- There is no `&&`, `||`, `if`, `while`, `for`, function or `$(...)`. The first two are errors. The others are taken as
  the names of programs, and aren't found.
- Wildcards are passed on as they are: `echo *` writes `*`.
- `NAME=value` must be alone in its command: `X=1 prog` is an error.
- A variable is never split: `$X` with spaces inside is one argument. One that is empty or missing is none, and `"$X"` is an
  empty one.
- `3>f`, `>&-` and `&>` are errors: a program gets only 0, 1 and 2.
- A text without `#!` is `not a program` when `sh` is asked to start it. `sh FILE` runs it.
- After Ctrl-C the rest of the line still runs: in `a; b`, `b`. Only in `.shrc` it doesn't.
- A line that needs more rows than the screen has is drawn wrong while it is changed in the middle, but it runs right. So
  does one that is being typed when the terminal gets another size.
- In `PS1`, a code of colors or a wide character puts the cursor in the wrong place.
- It writes `[12]` also with `-c`, so what a program reads from `popen("prog &", "r")` has it too.
