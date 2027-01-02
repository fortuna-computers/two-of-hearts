# Two of Hearts internals

How Two of Hearts works inside, for whoever changes it.

![Diagram: programs use libraries, of which the lowest makes the calls of the kernel. Everything is reached through the resolver, which calls one of the other kernel modules. The
module pc-link is beside the resolver and uses it too; only a PC, from outside, uses pc-link. The modules in
the lower row use the drivers, which use the hardware](img/internals.png)

Programs reach everything by a path, through the resolver. It finds which module has what is there:
`/sd/song.mp3` is of `fs`, and `/dev/audio` of `audio`. Then it calls the module, so that the program reads
and changes what is there as a stream, a block or a database, whichever it asks for. The modules in the
lower row are the ones that use a driver.

An arrow goes from who asks to who answers; events, such as a key press or a card put in, go
the other way. The modules also use each other, as `screen` uses `input`, which isn't drawn.
`introspection` has no path: it is only for debugging the system.

`pc-link` is at the top too, beside the resolver: it makes, for a program on the PC, the calls
that a program here can make, mostly to run tests. For paths it asks the resolver; it is a
[parent in `/proc`](process.md#modules-in-proc) like a program, reaches `introspection` directly, and the cable without a driver. Its arrow comes from outside
because programs can't use it: only the PC does, over the cable or, in the emulator, a socket.

The diagram shows the whole design. What has a dashed border isn't built yet, and may
still change. Of `screen`, all but the second picture and the windows is built. Of the resolver, registering what modules have, finding and opening it, databases, folders, streams and files are built.
The filled drivers are those of the [emulator](emulator.md), except `i2c_bus`, which only the [Nano](nano.md) has. Of the
others, the Nano has all. Of the userland, only [`play`](../user/play.md), [`terminal`](../user/terminal.md), [`shell`](../user/shell.md), [`sh`](../user/sh.md) and small test programs exist; they can start each other by the path of their file, and use streams.

The libraries are in levels, each on the one below. Built so far: most of
[`res2h`](../developer/res2h.md), the first functions of the standard [C library](c-library.md), inside it, the first
groups of [`base2h`](../developer/b2h-program.md) (the program itself, other programs, signals, folders, links, keyboard, mouse, settings, sound and network), and the first part of
[`soundfiles`](../developer/soundfiles.md):

- **`res2h`**, the resource library, manages resources; its functions `res2h_` do only that. A resource has a full path, and is a stream, a block or a
  database. The library opens, reads, writes, closes, moves and copies them. It is nearly the kernel's calls.
- **`base2h`**, our C library, knows what each thing is. It has functions with types for folders, programs, sound, the
  network and others. It is low-level too.
- The **standard C library** is musl. Its lowest part, which needs no other library (`malloc`, `strlen`, `qsort` and the
  like), is inside `res2h`, so that `base2h` can use it too. The rest is above `base2h`: files and `printf` (built, in
  [`core.1`](c-library.md#files)), and time, on `base2h`, and on `res2h` for opening, reading and writing, which `base2h` doesn't repeat; and the mathematics. All
  programs may use it, but the system's own programs use files through `res2h` and `base2h`, not with its `fopen`, which
  is for ported software.
- The **higher-level libraries** join several steps, or are for one kind of program, such as games.
- The **[POSIX layer](posix.md)** (begun) is only for software ported from other systems. It is built on the standard C library and `base2h`,
  with `res2h` or the kernel's calls for what they don't have. The system's own programs use it only inside a ported library.

A program may use any of them, also the lowest, for what the others don't cover.

[Kshell](../user/kshell.md) isn't in the diagram: it is beside the kernel, for when something is
wrong, and needs no program to work.

## From a program to a module

What happens in `cat /dev/audio/settings`, call by call. The resolver's part is built, and so are starting a program by its path and the calls for streams, and `/dev/audio/settings`; `cat` isn't yet.

![Diagram of the calls. cat calls stream_open, which reaches the resolver. The resolver finds
that /dev/audio is of the module audio and calls its open with "settings". Since that is a database and cat
wants a stream, the resolver calls list and then get for volume and mute, and writes them as TOML text. cat
then calls stream_read, which gives the text, and again, which gives ERROR_STREAM_END, and
stream_close](img/cat-settings.png)

- `process` keeps the list of what each program has open, so it sees every open and close. It isn't in the
  path of the data, and the resolver doesn't know what a program is.
- `audio` knows only its values. It never sees the path before `settings`, nor the TOML text.
- The text is made once, when it is opened, so a change of the volume halfway doesn't mix two versions.
- The names after `settings.` are the functions that `audio` put in that resource.
- For brevity, `audio` has only two [settings](audio.md#devaudiosettings) here, and one call is left out: the resolver first asks `get` for `""`,
  to know whether all of it is a list.

There are two kinds of page: [How it works](#how-it-works) describes in words, and
[Headers](#headers) is the reference, function by function.

## How it works

Descriptions, in words. Drivers, Parts, Audio, Input and PC link also have the reference of their headers,
at the end of the page.

- [Emulator](emulator.md): the kernel as a Linux program: running it, crashes, tests
- [Nano](nano.md): the kernel on the board: building, flashing, tests
- [Drivers](drivers.md): how the kernel reaches the hardware, and how to write a driver
- [Databases](database.md): values with keys, reading and changing them by path, and JSON and TOML text
- [Parts](parts.md): every driver and module in one list, with its status, errors, values and actions
- [Audio](audio.md): `/dev/audio`, which plays samples and notes, the mixer, the synthesizer, the MIDI messages and the instruments, with the bytes of one
- [Input](input.md): `/dev/keyboard/events`, all keyboards as one stream of short texts, `/dev/mouse/events`, the same for the mice, the layouts, dead keys, and the names of the keys
- [Screen](screen.md): `/dev/screen`, where programs draw and write characters on the monitor, its colors, its size and its screenshots
- [Network connections](net.md): `/net`, which connects to other computers by path, receives connections, sends messages by UDP, looks up names and pings, and has the computer's addresses and name
- [System](system.md): `/dev/clock`, `/dev/power`, `/dev/random`, `/dev/null` and `/dev/log`, and where the time comes from
- [Bluetooth](bluetooth.md): `/dev/bluetooth`: the start without a keyboard, searching, pairing, how the NVRAM keeps what is paired, and the settings
- [I2C](i2c.md): `/dev/i2c`, the chips on the I2C bus: their registers, and plain bytes
- [C library](c-library.md): musl in `/rom/lib`, what it has now, and how a program uses it, starts and ends
- [POSIX library](posix.md): `posix.1`, for ported programs: what it has now, what differs from Linux, and how it is compared with it
- [Kernel calls](calls.md): what programs ask of the kernel, by number
- [Init](init.md): how the kernel starts the first program, and what it does when that ends
- [Kshell's code](kernel-kshell.md): how kshell opens, its parts, and how to add a command
- [Formatting a card](format.md): the command `format` and how an empty FAT32 or exFAT is written, with the reference of its header
- [PC link](pc-link.md): how a program on a PC talks to the kernel; only in the emulator yet
- [PC scripts](pc-tool.md): the Python package with which scripts and tests use the PC link

## Headers

The reference of the kernel's C headers: what each is for, how it behaves, and its functions
one by one.

### Drivers

What all drivers share, and one header for each type of device.

- [driver.h](drivers.md#driverh): what all drivers share
- [graphics.h](drivers.md#graphicsh): modes, palette, copying rectangles, a game in a window, a text mode
- [keyboard.h](drivers.md#keyboardh): keys, lights
- [mouse.h](drivers.md#mouseh): movement, buttons, wheel
- [disk.h](drivers.md#diskh): sectors
- [sound.h](drivers.md#soundh): one stream of samples, volume
- [network.h](drivers.md#networkh): names, TCP, UDP, ping, interfaces
- [wifi.h](drivers.md#wifih): searching, joining and leaving networks
- [bluetooth.h](drivers.md#bluetoothh): searching and pairing
- [rtc.h](drivers.md#rtch): the clock that goes on while the computer is off
- [nvram.h](drivers.md#nvramh): small values that survive power-off
- [i2c.h](drivers.md#i2ch): exchanges with the chips on a bus

### Modules

The common code above the drivers.

- [fs.h](fs.md): the files of the cards, which it mounts by itself
- [ramdisk.h](ramdisk.md): the files of `/tmp`
- [rom.h](rom.md): the files of `/rom`, and their image
- [resolver.h](resolver.md): finds what is at a path, and how a module registers what it has; `module.h` and `resolver/resource.h` too
- [database.h](database.md#databaseh): reads, lists, changes and moves the values of a module, folder or file, and tells of their changes
- [stream.h](stream.md): reading and writing streams and files, with time limits, and waiting for several
- [settings.h](settings.md): `/settings`, the defaults and what the user changed, as one database for each program; and how the kernel's modules keep theirs
- [kernel/bluetooth.h](bluetooth.md#the-start-without-a-keyboard): what a computer without a keyboard says; the driver's `bluetooth.h` is another
- [ipc.h](ipc.md): the streams, blocks and databases that programs create, in `/shared`
- [pty.h](pty.md): what is between a terminal and its programs: the echo, editing a line, Ctrl-C and Ctrl-D
- [memory-stream.h](memory-stream.md): streams that are a queue in memory, pipes included, for the modules that create them
- [block.h](block.md): reading and writing any part of a file or block, and mapping it into memory
- [memory-block.h](memory-block.md): blocks in memory, for programs to share
- [copy.h](copy.md): copies and moves files and folders between any two places
- [process.h](process.md): starting, stopping and pausing programs, what they find when they start, and how they ended; `/proc`
- [first-program.h](init.md#first-programh): starting `/rom/bin/init`
- [audio/synth.h](audio.md#synthh): only inside `audio`: notes and instruments to samples
- [audio/midi.h](audio.md#midih): only inside `audio`: MIDI messages to notes
- [instrument.h](audio.md#instrumenth): an instrument of the synthesizer, and the MIDI message that hands it over, for programs too
- [screen/first-mode.h](screen.md#screenfirst-modeh): only for `screen` and kshell: the mode of a screen that has none
- [input/key.h](input.md#inputkeyh): only inside `input` and kshell: a key's number to its name and character; `input/layout.h` too
- [introspection.h](introspection.md): only for debugging: the state, values and actions of the drivers and modules, for programs
- [pc-link.h](pc-link.md#pc-linkh): the board's side of the PC link

### Libraries for programs

Code that runs in the program, in `library/`.

- [res2h.h](../developer/res2h.md): opens, reads and changes anything by its path. It is a shared library, `res2h.1`
- [wavfile.h](../developer/soundfiles.md#wavfileh): reads a WAV file, in the shared library `soundfiles.1`
- [midifile.h](../developer/soundfiles.md#midifileh): reads a MIDI file, message by message, in the same library
- [mp3.h](../developer/soundfiles.md#mp3h): reads an MP3 file, in the same library
- [mod.h](../developer/soundfiles.md#modh): plays a ProTracker module (MOD), in the same library
- [xmfile.h](../developer/soundfiles.md#xmfileh): plays a FastTracker 2 module (XM), in the same library
- [b2h-sound.h](../developer/b2h-sound.md): samples, notes, the volume and a beep, in the shared library `base2h.1`

### Other headers

What the drivers and modules are built on.

- [platform.h](platform.md): what the kernel asks of the hardware or PC it runs on
- [program-types.h](calls.md): the types and constants that programs share with the kernel, without its functions
- [log.h](kernel-log.md): the lines the kernel writes, and how to write one
- [part.h](parts.md#parth): registering a driver or module, its status and its actions
- [utilities/queue.h](utilities.md): code that drivers and modules share: a queue; `utf8.h` and `font.h` too
- [stored.h](stored.md): the NVRAM, for the modules that keep something there
- [value.h](parts.md#valueh): the tables of values
- [resolver/db-memory.h](database.md#db-memoryh): a database in memory; `db-node.h`, `db-compare.h`, `db-key.h`, `json.h` and `toml.h` too
- [resolver/folder.h](folder.md): files and folders, as any module gives them; `named.h` too, for those in memory
- [clock.h](clock.md): the date and time, for what keeps files
- [fs/tree.h](tree.md): only inside fs: who keeps the files of a card, and the FAT code
- [format-card.h](format.md#format-cardh): only inside kshell: writes an empty FAT32 or exFAT on a card
- [packet.h](pc-link.md#packeth): the packets of the PC link: building and finding them
- [connection.h](pc-link.md#connectionh): the PC link's connection: messages that arrive once and in order
