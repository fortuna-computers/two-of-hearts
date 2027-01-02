# rom.h

The files of `/rom`, which come with the system and can only be read (`kernel/rom.h`). They
are packed into one file, the image. The [resolver](resolver.md) finds them, and what can be done
with them is in [Files and folders](folder.md). Programs can open them as [streams](stream.md),
[blocks](block.md#from-a-program) and [databases](database.md#from-a-program).

- [Adding a file](#adding-a-file)
- [The programs](#the-programs)
- [The tools](#the-tools)
- [The script](#the-script)
- [The image](#the-image)
- [Reading](#reading)
- [When the image is bad](#when-the-image-is-bad)
- [Looking and commanding](#looking-and-commanding)
- [Functions](#functions)

## Adding a file

Put it in the folder `rom/` of the repository, which has the tree of `/rom`, then run `make`
and start the emulator again. For the Nano, run `make nano-flash`.

- The date is that of the PC's file. So is the executable mark, from the owner's permission.
- `rom/settings` has the defaults of [the settings](settings.md#the-two-layers), a file for each database.
- A link stays a link, with the same target. `rom/bin` has only those of the tools: `[` leads to `test`, and `gunzip` to `gzip`.
- What starts with a dot is left out.
- `/rom/lib`, with the [libraries of programs](c-library.md), and `/rom/bin`, with [the programs](#the-programs), aren't
  in `rom/`, but for links: the build makes them, and adds them with `--add`.
- So is `/rom/lib/iconv`, with [the tables](c-library.md#the-tables) of character sets.

`make` writes the image to `build/pc/rom.img`, beside the emulator, which finds it there.
`make run ROM=<file>` uses another one. A running emulator keeps the image it started with.
On the Nano it is in [a partition of the flash](nano.md#the-flash), which has room for 13.9 MB.

## The programs

`/rom/bin` has the system's programs, such as [`init`](init.md), [`play`](../user/play.md), [`db`](../user/db.md), [`terminal`](../user/terminal.md), [`shell`](../user/shell.md) and [`sh`](../user/sh.md), without an ending in their names. Each folder
of `programs/` is one, `programs/play/`, with all its `.c` files. To add another:

1. Put its files in a new folder.
2. Name [the libraries](c-library.md#the-libraries) that it uses in the `Makefile`: `LIBRARIES_play := soundfiles.1 core.1 base2h.1 res2h.1`.

A program that names `posix.1`, as `sh` does, is a [ported one](posix.md#a-program-that-uses-it), and sees all that is in
musl's headers.

One with [the terminal's core](../developer/terminal.md#using-it) inside is also named in `terminal-rules` of the
`Makefile`, as `terminal` is. `gzip` has zlib inside, from
`third_party/zlib`, of which `programs/tools.mk` names the files and the options (`ZLIB_FILES`, `ZLIB_CFLAGS`), and
`gzip-rules` of the `Makefile` links only what it uses. `rom/bin/gunzip` is a link to it, and it looks at the name that it was started with.
`shell` has files of [kshell](kernel-kshell.md) inside, which `SHELL_KSHELL_FILES` names, and `init` has the shell's `words.c`.

They are compiled as [any program](c-library.md#a-program-that-uses-it), with `-Os`, to `build/pc/bin/` and
`build/nano/bin/`. The board's image has those of `build/nano/bin/small/`, without symbols; the others stay for
`addr2line`.

## The tools

The [shell tools](../user/tools.md), such as `ls`, are one program each too, but most are of one file, and they have no folder in `programs/`.
`programs/tools.mk` has their names and says where their files are. The `Makefile` includes it and has the rules.

- **From sbase**, in `third_party/sbase` (`SBASE_TOOLS`): each is the `.c` file of the same name, but for `install`, which is
  `xinstall.c`. What they share, `libutil` and `libutf`, is in an archive, so that each has only what it uses.
- **Our own**, in `programs/tools` (`OWN_TOOLS`), such as `ps`: each is the `.c` file of the same name, with its name and usage
  in `tool_name` and `tool_usage`. They share `common.c`, in an archive too. `test/user/own-tools.py` tests them.
- To add one of either, put its name there. For a second name of a tool, put a link in `rom/bin`.
- **From elsewhere** (`PORTED_TOOLS`), such as [`vi`](../user/vi.md), from `third_party/neatvi`: each has several files, named in
  `TOOL_FILES_<name>`, and its own flags in `TOOL_CFLAGS_<name>`. To add another, put its name and these two there.
- **The libraries**: our own use `core.1`, `base2h.1` and `res2h.1`. The others may use `posix.1`, `text.1` and `math.1`
  too. `text.1`, `math.1` and `core.1` are named in a file only if it uses them, so that the others don't load them.
- **`programs/tools/port.h`** comes before each file of others. It makes `PATH_MAX` 1024, the kernel's limit: some functions have several
  paths on a stack of 64 KB.
- Each change of ours in others' files has a comment with `Two of Hearts:`, so that
  `grep -rn "Two of Hearts:" third_party/sbase third_party/neatvi` lists them.
- **Made files**: `bc.c`, which `bison` makes of `bc.y`, and `getconf.h` are in the repository, so the build calls neither.
  The `Makefile` has an empty rule for it, or `make` would call `yacc`. The commands: `third_party/sbase/README.md`.
- **`bc.library`**, what `bc -l` reads, goes to `/rom/lib/bc.library` (`BC_LIBRARY`).
- **Starting programs**: there is no `fork`, so they use [`vfork`](posix.md#starting-programs), and wait for the child.
- **For the PC's Linux** the same files are compiled to `build/pc/tools-linux/`. `test/user/tools.py` and
  `tools-files.py` run about 1,000 command lines there and in the emulator, and both must give the same output and result. To test one more, add a line to its tables. One
  that differs on purpose is a `Differs`, with our answer and the reason. The Nano runs only its `smoke` test.

## The script

```sh
scripts/make-rom.py --version 1.0 rom rom.img  # makes an image
scripts/make-rom.py --list rom.img             # checks one and prints its files
```

- `--max-size BYTES` refuses to make a larger one.
- `--version-from FILE`, in place of `--version`, takes it from the `version.h` that `make`
  writes.
- `--header FILE` also writes a C header with the image's `table_crc`, as `ROM_TABLE_CRC`. The
  tests use it to check that they have the image they were built with.
- `--add PATH=FILE`, as often as needed, also puts a file of another place in the image, such as
  `--add lib/res2h.1=build/pc/lib/res2h.1`. Folders that aren't there are made, with the file's date. A path that is
  already in the image, or a file that isn't there, is refused.
- If nothing changed, the image isn't written. Otherwise the script says how many bytes it has.
- It refuses, naming the file, anything but files, folders and links, a name that isn't UTF-8
  or has more than 255 characters, and a link's target of more than 1,023 bytes.

## The image

The header, the entries, the names and the contents, in this order. Numbers are
little-endian.

The header has 64 bytes:

| Offset | Field | |
|---|---|---|
| 0 | `magic` | the bytes `2ROM` |
| 4 | `format` | 1 |
| 8 | `image_size` | bytes of all of it |
| 12 | `count` | entries, at least 1 |
| 16 | `names_size` | bytes of the names |
| 20 | `contents_crc` | of all after the names |
| 24 | `version` | of the build: 36 bytes, text ended by zeros |
| 60 | `table_crc` | of the 60 bytes above, the entries and the names |

Both checksums are CRC-32, as zlib's.

Each entry has 24 bytes:

| Offset | Field | |
|---|---|---|
| 0 | `changed` | 64 bits, microseconds since 1970, UTC |
| 8 | `name` | where its name starts in the names |
| 12 | `start` | where its content starts in the image |
| 16 | `size` | bytes |
| 20 | `type` | one byte: 0 file, 1 folder, 2 link |
| 21 | `executable` | one byte, 0 or 1 |
| 22 | | zeros |

- Entry 0 is `/rom` itself, with an empty name.
- Of a folder, `start` is the number of its first child, and `size` how many it has. They are
  together, sorted by the bytes of their names.
- A name ends with a zero. A link's content is its target, without one.
- Contents start at multiples of 4.

## Reading

`rom_init` puts the entries and names in memory, for good: 24 bytes and the name for each
file, at most 1 MB in all. Contents are read from the image each time, with
[`platform_rom_read`](platform.md#platform_rom_read).

- A name is found by halving, so large folders are fast. Capitals matter.
- Everything has the mark `read_only`, and nothing has the functions that would change it. Opening a file
  with `OPEN_WRITE`, or creating one, is `ERROR_FILE_READ_ONLY`.
- Of what a file has beyond reading, only `name` is there.
- The files never change after `rom_init`, so reading has no lock. The list of what is open needs none
  either: `open` and `close` take turns.
- On the Nano, 300,000 bytes take 40 ms in calls of 4 KB and 36 ms in larger ones: 7.5 to
  8.3 MB/s, without video.

## When the image is bad

The system starts anyway. The log says why, the part `rom` has failed, so kshell's `check`
shows it, and opening anything in `/rom` is `ERROR_GONE`.

| The log says | |
|---|---|
| there is no image | the emulator found no `rom.img` beside it |
| the image is blank | the flash was never written |
| that isn't an image of /rom | another file, or one shorter than the header |
| the image has another format | made by another version of the script |
| the image is damaged | its table, its sizes or its end |
| the image can't be read | the flash or the PC's disk failed |

At the start only the table is checked. `do rom verify` checks the contents too.

If the image and the kernel come from different builds, the log has a warning with both
versions, and `rom` works.

## Looking and commanding

The [part](parts.md) `rom` has these values, for kshell's `show rom`:

| Value | |
|---|---|
| `files` | how many there are, with folders and links |
| `size` | bytes of the image |
| `version` | of the build that made it; at most 35 bytes |

And one action: `do rom verify` reads all the contents and compares their checksum. It answers
`12 files, all good`, or `damaged`.

## Functions

### rom_init

```c fragment
void rom_init(void);
```

Reads the image's table, and registers `/rom` and the part. [`MODULE`](resolver.md#module) has the
kernel call it.
