# sh

The small Unix shell that ported programs call, with `system()`, `popen()` or a script that begins with `#!/bin/sh`. It
is the one of Ace of Clubs. The shell to type in is [another one](shell.md).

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
- **Alone**: those of its input. A program that it starts reads what comes after its own line. There is no prompt yet, also in
  a terminal.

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

**Its own commands**: `cd [DIR]`, `pwd`, `exit [CODE]`, `shift [N]`, `set`, `unset NAME...`, `jobs`, `alias [NAME=TEXT]`,
`unalias NAME...`. They can't be in a pipe, have a file or run in the background.

**Aliases**: after `alias NAME=TEXT`, from the next line on, TEXT takes the place of NAME where a command begins. It may
have arguments, pipes and `;`. At most 32.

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
- It writes `[12]` also with `-c`, so what a program reads from `popen("prog &", "r")` has it too.
