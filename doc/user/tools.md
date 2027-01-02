# Shell tools

The usual small programs of a Unix, such as `ls`, `grep` and `sort`, in `/rom/bin`. Each does one thing, and [`sh`](sh.md)
or the [shell](shell.md) joins them with pipes:

```sh
ls -l /sd/music | grep mp3 | sort -k 5n | tail -n 3
```

Most come from [sbase](https://core.suckless.org/sbase/), a small collection that follows POSIX. They have the options of
POSIX and few more: what is special to the GNU tools, such as `--help` and the other long options, isn't there. A wrong
option shows the usage.

`shell` has commands of its own with some of these names, such as `ls` and `cat`, and they come first: there,
`/rom/bin/ls` is the one of this page.

- [Files and folders](#files-and-folders)
- [Texts](#texts)
- [Comparing and checking](#comparing-and-checking)
- [Calculating and conditions](#calculating-and-conditions)
- [Programs and the computer](#programs-and-the-computer)
- [What is different here](#what-is-different-here)

Without a FILE, or with `-` as one, those that read texts read their input. They end with 0 if all went well. `grep`, `cmp`
and `test` give 1 for "no" and 2 for an error. Texts are UTF-8.

## Files and folders

| Tool | | Usage |
|---|---|---|
| `basename` | the last part of a path, without the SUFFIX | `basename PATH [SUFFIX]` |
| `chmod` | changes who may write and run a file ([only two marks](#what-is-different-here)) | `chmod [-R] MODE FILE...` |
| `dd` | copies in blocks, and converts | `dd [if=FILE] [of=FILE] [bs=N] [count=N] [skip=N] [seek=N] [conv=LIST]` |
| `dirname` | a path without its last part | `dirname PATH` |
| `du` | how much room files and folders take | `du [-a \| -s] [-d DEPTH] [-h] [-k] [-H \| -L \| -P] [-x] [FILE...]` |
| `install` | copies, with the mode, and makes folders | `install [-m MODE] [-D] SOURCE... DEST`, `install [-m MODE] -t DEST SOURCE...`, `install [-m MODE] -d DIR...` |
| `ln` | makes links: always with `-s` here | `ln [-f] -s TARGET [NAME]`, `ln [-f] -s TARGET... DIR` |
| `ls` | lists folders, a name in each line | `ls [-1AacdFfHhiLlnpqRrtUu] [FILE...]` |
| `mkdir` | makes folders | `mkdir [-p] [-m MODE] NAME...` |
| `mktemp` | makes a file or a folder (`-d`) with a name that nobody has | `mktemp [-dqtu] [-p DIR] [TEMPLATE]` |
| `pathchk` | whether a path could be used | `pathchk [-pP] PATH...` |
| `pwd` | the current folder | `pwd [-L \| -P]` |
| `readlink` | where a link leads | `readlink [-f] [-n] PATH` |
| `rm` | removes files, and with `-r` folders | `rm [-f] [-iRr] FILE...` |
| `rmdir` | removes empty folders | `rmdir [-p] DIR...` |
| `split` | cuts a file into several | `split [-a N] [-b SIZE \| -l LINES] [-d] [FILE [PREFIX]]` |
| `sync` | does [nothing](#what-is-different-here) | `sync` |
| `touch` | makes a file, or changes its date | `touch [-acm] [-d TIME \| -r FILE \| -t TIME \| -T SECONDS] FILE...` |
| `unlink` | removes one file | `unlink FILE` |
| `which` | where a program is | `which [-a] NAME...` |

## Texts

| Tool | | Usage |
|---|---|---|
| `cat` | writes files one after the other | `cat [-u] [FILE...]` |
| `cols` | puts lines side by side in columns | `cols [-c WIDTH] [FILE...]` |
| `cut` | parts of each line: bytes, characters or fields | `cut -b LIST [-n] [FILE...]`, `cut -c LIST [FILE...]`, `cut -f LIST [-d CHAR] [-s] [FILE...]` |
| `ed` | the line editor | `ed [-s] [-p PROMPT] [FILE]` |
| `expand`, `unexpand` | tabs to spaces, and back | `expand [-i] [-t LIST] [FILE...]`, `unexpand [-a] [-t LIST] [FILE...]` |
| `fold` | cuts long lines | `fold [-bs] [-w WIDTH] [FILE...]` |
| `grep` | the lines with a pattern | `grep [-EFHchilnqsvwx] [-e PATTERN] [-f FILE] [PATTERN] [FILE...]` |
| `head`, `tail` | the first or the last lines; `tail -f` goes on | `head [-n N] [FILE...]`, `tail [-f] [-c N \| -m N \| -n N] [FILE...]` |
| `join` | joins the lines of two sorted files by a field | `join [-1 N] [-2 N] [-o LIST] [-e TEXT] [-a N \| -v N] [-t CHAR] FILE1 FILE2` |
| `nl` | numbers the lines | `nl [-p] [-b TYPE] [-d CHARS] [-f TYPE] [-h TYPE] [-i N] [-l N] [-n FORMAT] [-s TEXT] [-v N] [-w WIDTH] [FILE]` |
| `od` | shows bytes as numbers | `od [-bdosvx] [-A d\|o\|x\|n] [-E \| -e] [-j SKIP] [-N COUNT] [-t TYPE] [FILE...]` |
| `paste` | joins files line by line | `paste [-s] [-d LIST] FILE...` |
| `rev` | turns each line around | `rev [FILE...]` |
| `sed` | changes lines by a script | `sed [-nrE] SCRIPT [FILE...]`, `sed [-nrE] [-e SCRIPT]... [-f FILE]... [FILE...]` |
| `sort` | sorts lines | `sort [-Cbcdfimnru] [-o FILE] [-t CHAR] [-k KEY]... [FILE...]` |
| `sponge` | reads all, and only then writes the file, which may be the one that was read | `sponge FILE` |
| `strings` | the texts inside a binary file | `strings [-a] [-n LENGTH] [-t FORMAT] [FILE...]` |
| `tee` | writes its input to files too | `tee [-ai] [FILE...]` |
| `tr` | changes or removes characters | `tr [-cCds] SET1 [SET2]` |
| `tsort` | an order in which each comes before those that need it | `tsort [FILE]` |
| `uniq` | joins equal lines that follow each other | `uniq [-c] [-d \| -u] [-f FIELDS] [-s CHARS] [INPUT [OUTPUT]]` |
| `uuencode`, `uudecode` | bytes as text, and back; `-m` is base64 | `uuencode [-m] [FILE] NAME`, `uudecode [-m] [-o FILE] [FILE]` |
| `wc` | counts lines, words, bytes or characters (`-m`) | `wc [-c \| -m] [-lw] [FILE...]` |

## Comparing and checking

| Tool | | Usage |
|---|---|---|
| `cksum` | the checksum of POSIX, and the size | `cksum [FILE...]` |
| `cmp` | where two files begin to differ | `cmp [-l \| -s] FILE1 FILE2` |
| `comm` | the lines that two sorted files share or not | `comm [-123] FILE1 FILE2` |
| `md5sum`, `sha1sum`, `sha256sum`, `sha512sum` | checksums; `-c` checks those of a list | `sha256sum [-c] [FILE...]` |

## Calculating and conditions

| Tool | | Usage |
|---|---|---|
| `cal` | a calendar | `cal [-1 \| -3 \| -y \| -n N] [-s \| -m \| -f DAY] [-c COLUMNS] [[MONTH] YEAR]` |
| `dc` | a calculator with a stack and as many digits as one wants | `dc [-i] [FILE...]` |
| `expr` | calculates, compares and takes texts apart | `expr EXPRESSION` |
| `false`, `true` | only give 1, and 0 | |
| `seq` | numbers in a row | `seq [-w] [-f FORMAT] [-s TEXT] [START [STEP]] END` |
| `test`, `[` | whether something is true of files, texts or numbers | `test EXPRESSION`, `[ EXPRESSION ]` |

## Programs and the computer

| Tool | | Usage |
|---|---|---|
| `date` | the date, and sets it | `date [-u] [-d SECONDS] [+FORMAT \| MMDDhhmm[[CC]YY]]` |
| `echo` | writes its arguments | `echo [-n] [TEXT...]` |
| `env` | starts a program with other variables, or shows them | `env [-i] [-u NAME]... [NAME=VALUE]... [PROGRAM [ARG...]]` |
| `hostname` | the computer's name | `hostname` |
| `kill` | sends a signal to programs, by their numbers | `kill [-s NAME \| -N \| -NAME] NUMBER...`, `kill -l [N]` |
| `logger` | writes a line in [the log](pc-link.md#log) | `logger [-is] [-p PRIORITY] [-t TAG] [MESSAGE...]` |
| `logname`, `whoami` | the user, always `user` | |
| `nice`, `renice` | starts a program with less priority, or changes that of one that runs | `nice [-n N] PROGRAM [ARG...]`, `renice -n N NUMBER...` |
| `nohup` | starts a program that goes on when the terminal closes | `nohup PROGRAM [ARG...]` |
| `printenv` | variables | `printenv [NAME...]` |
| `printf` | writes by a format | `printf FORMAT [ARG...]` |
| `sleep` | waits | `sleep SECONDS` |
| `tty` | the terminal of its input | `tty` |
| `uname` | the system | `uname [-amnrsv]` |
| `yes` | writes the same line until somebody ends it | `yes [TEXT]` |

## What is different here

- **`sync`** saves nothing: each program saves its own files, when it closes them.
- **`ln`** without `-s` is an error, since our cards have no hard links. With `-f` it has by then removed the file that was
  there.
- **`chmod`** changes only whether a file can be written and run, for everybody alike. `chmod 600` leaves `-rw-r--r--`.
- **A file has one date.** `ls -u` and `ls -c` show that one, and `touch -a` changes nothing.
- **`hostname NAME`** is an error: [the network's settings](settings.md#the-network) have the name.
- **`nice`**: anyone may also give a program more priority, and change that of any other.
- **The output in a pipe** comes line by line, also when the program didn't ask for it.

What they lack, beside the GNU tools:

- `ls` has no columns: `ls | cols` does it.
- `od -x` and the other numbers have spaces in front and not zeros. `od` has no `-c`: `-t c` does it.
- `date -d` and `touch -T` take seconds since 1970, and `touch -d` a date such as `2027-01-02T12:00:00`.
- `sleep` takes only whole seconds.
- `tail` of several files, sent to a file, writes their names after the texts.

## See also

[`sh`](sh.md), [`shell`](shell.md), [how they are built](../internals/rom.md#the-tools)
