# Shell tools

The usual small programs of a Unix, such as `ls`, `grep` and `sort`, in `/rom/bin`. Each does one thing, and [`sh`](sh.md)
or the [shell](shell.md) joins them with pipes:

```sh
ls -l /sd/music | grep mp3 | sort -k 5n | tail -n 3
```

Most come from [sbase](https://core.suckless.org/sbase/), a small collection that follows POSIX. They have the options of
POSIX and few more: what is special to the GNU tools, such as `--help` and the other long options, isn't there. A wrong
option shows the usage.

[`vi`](vi.md), the editor, has a page of its own.

`shell` has commands of its own with some of these names, such as `ls` and `cat`, and they come first: there,
`/rom/bin/ls` is the one of this page.

- [Files and folders](#files-and-folders)
- [Texts](#texts)
- [Comparing and checking](#comparing-and-checking)
- [Calculating and conditions](#calculating-and-conditions)
- [Programs and the computer](#programs-and-the-computer)
- [Colors of ls](#colors-of-ls)
- [Finding, and running](#finding-and-running)
- [Archives](#archives)
- [Compressing](#compressing)
- [bc](#bc)
- [Deep folders](#deep-folders)
- [Our own](#our-own)
- [What is different here](#what-is-different-here)

Without a FILE, or with `-` as one, those that read texts read their input. They end with 0 if all went well. `grep`, `cmp`
and `test` give 1 for "no" and 2 for an error. Texts are UTF-8.

## Files and folders

| Tool | | Usage |
|---|---|---|
| `basename` | the last part of a path, without the SUFFIX | `basename PATH [SUFFIX]` |
| `chmod` | changes who may write and run a file ([only two marks](#what-is-different-here)) | `chmod [-R] MODE FILE...` |
| `cp` | copies files, and with `-r` [folders](#deep-folders) | `cp [-afipv] [-R [-H \| -L \| -P]] SOURCE... DEST` |
| `dd` | copies in blocks, and converts | `dd [if=FILE] [of=FILE] [bs=N] [count=N] [skip=N] [seek=N] [conv=LIST]` |
| `dirname` | a path without its last part | `dirname PATH` |
| `du` | how much room files and folders take | `du [-a \| -s] [-d DEPTH] [-h] [-k] [-H \| -L \| -P] [-x] [FILE...]` |
| `find` | finds files in folders by name, type, size or date, and runs programs on them ([examples](#finding-and-running)) | `find [-H \| -L] PATH... [EXPRESSION]` |
| `gzip`, `gunzip` | [compresses](#compressing) files, and takes them out again | `gzip [-cdfk] [-1...-9] [FILE...]`, `gunzip [-cfk] [FILE...]` |
| `install` | copies, with the mode, and makes folders | `install [-m MODE] [-D] SOURCE... DEST`, `install [-m MODE] -t DEST SOURCE...`, `install [-m MODE] -d DIR...` |
| `ln` | makes links: always with `-s` here | `ln [-f] -s TARGET [NAME]`, `ln [-f] -s TARGET... DIR` |
| `ls` | lists folders, a name in each line, [with colors](#colors-of-ls) | `ls [-1AacdFfHhiLlnpqRrtUu] [FILE...]` |
| `mkdir` | makes folders | `mkdir [-p] [-m MODE] NAME...` |
| `mktemp` | makes a file or a folder (`-d`) with a name that nobody has | `mktemp [-dqtu] [-p DIR] [TEMPLATE]` |
| `mv` | moves or renames; to another card it copies, then removes | `mv [-f] SOURCE... DEST` |
| `pathchk` | whether a path could be used | `pathchk [-pP] PATH...` |
| `pwd` | the current folder | `pwd [-L \| -P]` |
| `readlink` | where a link leads | `readlink [-f] [-n] PATH` |
| `rm` | removes files, and with `-r` folders | `rm [-f] [-iRr] FILE...` |
| `rmdir` | removes empty folders | `rmdir [-p] DIR...` |
| `split` | cuts a file into several | `split [-a N] [-b SIZE \| -l LINES] [-d] [FILE [PREFIX]]` |
| `sync` | does [nothing](#what-is-different-here) | `sync` |
| `tar` | joins files and folders in one [archive](#archives), lists it, and takes them out | `tar c [-C DIR] [-f FILE] [-h] [-v] [-z] PATH...`, `tar x\|t [-C DIR] [-f FILE] [-m] [-v] [-z] [FILE...]` |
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
| `bc` | a calculator that one writes to as in mathematics, with as many digits as one wants ([more](#bc)) | `bc [-cdls] [-p DC] [FILE...]` |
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
| [`db`](db.md) | shows, changes and watches databases, such as settings; one of our own | `db list PATH [KEY]` and others |
| `echo` | writes its arguments | `echo [-n] [TEXT...]` |
| `env` | starts a program with other variables, or shows them | `env [-i] [-u NAME]... [NAME=VALUE]... [PROGRAM [ARG...]]` |
| `getconf` | a limit of the system, such as `PATH_MAX /` | `getconf NAME [PATH]` |
| `hostname` | the computer's name | `hostname` |
| `kill` | sends a signal to programs, by their numbers | `kill [-s NAME \| -N \| -NAME] NUMBER...`, `kill -l [N]` |
| `logger` | writes a line in [the log](pc-link.md#log) | `logger [-is] [-p PRIORITY] [-t TAG] [MESSAGE...]` |
| `logname`, `whoami` | the user, always `user` | |
| `nice`, `renice` | starts a program with less priority, or changes that of one that runs | `nice [-n N] PROGRAM [ARG...]`, `renice -n N NUMBER...` |
| `nohup` | starts a program that goes on when the terminal closes | `nohup PROGRAM [ARG...]` |
| `printenv` | variables | `printenv [NAME...]` |
| `printf` | writes by a format | `printf FORMAT [ARG...]` |
| `setsid` | starts a program in a group of its own, and doesn't wait for it | `setsid [-f] PROGRAM [ARG...]` |
| `sleep` | waits | `sleep SECONDS` |
| `time` | runs a program, and says how long it took | `time [-p] PROGRAM [ARG...]` |
| `tty` | the terminal of its input | `tty` |
| `uname` | the system | `uname [-amnrsv]` |
| `xargs` | runs a program with the words that it reads as arguments ([examples](#finding-and-running)) | `xargs [-0prtx] [-E END] [-I TEXT] [-n N] [-P N] [-s BYTES] [PROGRAM [ARG...]]` |
| `yes` | writes the same line until somebody ends it | `yes [TEXT]` |

## Colors of ls

In a terminal, folders are blue, links cyan and programs green. In a pipe or a file there are no colors, nor with
`NO_COLOR` set, as in `env NO_COLOR=1 ls`. They take time on a card, since each file must be looked at: 1.1 s for 100 files,
and 0.3 without them.

## Finding, and running

```sh
find /sd/music -name '*.mp3'                     # in all the folders below
find . -type f -newer notes.txt                  # files changed after this one
find . -name .git -prune -o -type f -print       # but not those in folders called .git
find . -name '*.txt' -exec grep -l music {} ';'  # a grep for each file
find . -name '*.txt' -exec grep -l music {} +    # as few greps as possible
find . -name '*.txt' -print0 | xargs -0 wc -l    # the same by xargs, also with spaces in the names
seq 9 | xargs -n 3 echo                          # three in each line
ls | grep wav | xargs -I @ cp @ /sd/old/@        # @ is the name
```

A program gets at most 16 KB of arguments and variables together, so with many names `xargs` and `-exec ... +` start it
several times.

`xargs` ends with 123 if a program failed, 124 if one gave 255, 125 if one was stopped, 126 if it can't be run, and 127 if
it isn't there.

## Archives

```sh
tar cf songs.tar songs      # makes it
tar tf songs.tar            # lists it
tar xf songs.tar -C /sd/old # takes all out there
tar xf songs.tar songs/one.mp3
tar czf songs.tgz songs     # compressed, by gzip
tar xzf songs.tgz           # the -z is needed here too
```

The archives are those of other systems, both ways. What is different:

- A name may have up to 1,023 bytes, and the target of a link 99: a longer one is cut.
- Devices and pipes in an archive are left out, with an error, and the rest comes out.
- A hard link in it, which our cards don't have, ends `tar` with an error.
- `-z` starts [`gzip`](#compressing). The other letters for compressed archives, `-j`, `-J`, `-Z` and `-a`, need programs that
  aren't here.

## Compressing

```sh
gzip letter.txt              # makes letter.txt.gz, and removes letter.txt
gunzip letter.txt.gz         # the other way round
gzip -k -9 letter.txt        # keeps it, and compresses as much as it can
gunzip -c letter.txt.gz | wc # only writes what is inside
ls -l /sd | gzip >list.gz
```

The files are those of other systems, both ways.

| Option | |
|---|---|
| `-c` | writes to the output, and leaves the file as it is |
| `-d` | takes out, as `gunzip` does |
| `-f` | writes over a file that is there, and compressed data to a terminal. With `-c`, passes on what isn't compressed |
| `-k` | keeps the old file |
| `-1` to `-9` | from fast to small. Without it, 6 |

- The new file has the date and the marks of the old one, which is removed only when the new one is complete. After an
  error or Ctrl-C the old one is still there, and nothing of the new one.
- `gunzip` takes names that end with `.gz`, and with `.tgz`, which becomes `.tar`.
- Several compressed files joined in one come out as one.
- A file that is damaged or was cut is an error. With `-c`, what came before it is already written.
- 1 MB of text takes the Nano 1.5 s to compress, 0.8 with `-1`, and 0.3 to take out, in `/tmp`; on a card 1.6 and 0.5.

## bc

```sh
echo '2^200' | bc
echo 'scale=20; 1/7' | bc
echo '4*a(1)' | bc -l       # with s, c, a, l, e and j: sine, cosine, arctangent, logarithm, exponential, Bessel
```

Without `-l`, `scale`, the number of digits after the point, is 0 at first. Names have one letter, but with `-s`. It
translates what it reads for [`dc`](#calculating-and-conditions), which does the calculating: `-c` shows the
translation. `bc` ends with 1 after a mistake in what it read; a division by zero only says so.

## Deep folders

100 folders inside each other work in all the tools. With more, those that go into folders may run out of their stack of
64 KB, and end as a [crash](../internals/process.md): on the Nano `du`, `rm -r` and `tar` did at 200, and `cp -r`, `find` and
`ls -R` still worked. What was removed or copied until then stays so. To remove deeper ones, move a folder from the
middle out of it with `mv` first, and remove both.

On a card, 100 inside each other take `cp -r` and `rm -r` some 80 s each, since each path is followed from its start.

## Our own

These were written for this computer, as [`db`](db.md) was, and have only the options shown.

| Tool | | Usage |
|---|---|---|
| `base64` | any bytes as text, and back with `-d`. Lines of 76 characters, or COLUMNS; 0 is a single line | `base64 [-d] [-w COLUMNS] [FILE]` |
| `clear` | empties the terminal, also the lines that went out at the top | `clear` |
| `df` | how much room [each card](#df) has | `df [-h] [PATH...]` |
| `file` | [what is in a file](#file), by how it begins | `file FILE...` |
| `ps` | the [programs](#ps) that are running | `ps` |
| `stat` | [what is known](#stat) of a file, a folder or anything else | `stat FILE...` |
| `uptime` | the time, and how long the computer has been on | `uptime` |

They give 1 if something failed, and go on with the next FILE or PATH. A wrong option shows the usage, and gives 2.

`uptime` leaves out the time while nobody has set the clock, as after a power cut without a network.

### ps

```
  PID  PPID STATE       TIME   MEM NAME
    1     0 running        -     0 pc-link
    2     1 running  0:00.12  740K sh
    3     2 running  0:00.00  340K ps
```

- `PID` is the program's number, and `PPID` that of the program that started it, or 0.
- `STATE`: `running`, `paused` or `ending`.
- `TIME` is how long it has used the processor, in minutes, seconds and hundredths. `-`: not known.
- `MEM` is its memory, with its own copy of the libraries.

Parts of the system, such as `pc-link`, are there too, without memory of their own.

### df

```
Filesystem  1K-blocks       Used  Available Use% Mounted on
/dev/sd      31154688    1204480   29950208   4% /sd
```

Without a PATH it shows each card that is in. With one, the card where that file or folder is. With `-h` the sizes are
such as `1.2G`, in units of 1,024. What is on no card, such as `/rom` and `/tmp`, has a `-` for each number. The first time
may take long with a large card.

### stat

```
path: /sd/music/song.mp3
type: file
size: 4194304
date: 2027-01-02 12:34:56.000000 -0300
executable: false
read_only: false
id: 812
device: 4
```

The values are those of [its folder](../internals/folder.md#a-folder-as-a-database), with the date in local time. Two paths
with the same `id` and `device` are the same file. Of a link it shows the link itself, and in `to` where it leads. In `/`
and `/dev` everything says that it is a folder.

### file

```
/rom/bin/sh: a program for this computer
song.xm: an XM module
notes: UTF-8 text
/bin: a link to /rom/bin
```

It looks at the beginning, 4 KB, and never at the name. It knows:

- programs and libraries, for this computer or for another, and scripts, with the program that runs them;
- texts, in ASCII or UTF-8;
- sounds: WAV, MP3, MOD, XM and MIDI;
- pictures: PNG, BMP, GIF and JPEG;
- gzip, tar and zip, and an image of `/rom`.

Anything else is `data`. What isn't a file is a folder, a link, a stream, a block or a database.

## What is different here

- **`time`** knows only the real time: `user` and `sys` are always 0. It takes a program, not a whole pipe.
- **`cp -p`** keeps the date, and the two marks that `chmod` changes.
- **`cp`** doesn't copy devices, pipes and sockets with `-a`: it is an error. Without `-a` or `-r` it reads them as files.
- **`mv`** has no question before it writes over a file.
- **`setsid`** makes a group, which Ctrl-C doesn't reach; there are no sessions.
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
- `find` has no `-maxdepth`, `-delete` or `-iname`.
- `sleep` takes only whole seconds.
- `tail` of several files, sent to a file, writes their names after the texts.

## See also

[`sh`](sh.md), [`shell`](shell.md), [how they are built](../internals/rom.md#the-tools)
