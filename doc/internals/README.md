# Two of Hearts internals

How Two of Hearts works inside, for whoever changes it.

![Diagram: programs find what is at a path with the resolver, and use it through the view, which calls one
of the other kernel modules. The module pc-link is beside the resolver and the view, and calls the resolver too; only a PC, from outside, uses it. The ones in the lower row use the drivers, which use the hardware](img/internals.png)

Programs reach everything by a path. The resolver only finds what is there and which module
answers for it: `/sd/song.mp3` is of `fs`, and `/dev/audio` of `audio`. Then `view` opens
it: through it a program reads and changes what is there, as a stream, a block or a
database, whichever it asks for. The modules in the lower row are the ones that use a driver.

An arrow goes from who asks to who answers; events, such as a key press or a card put in, go
the other way. The modules also use each other, as `windows` uses `input`, which isn't drawn.
`introspection` has no path: it is only for debugging the system.

`pc-link` is at the top too, beside `resolver` and `view`: it makes, for a program on the PC, the calls
that a program here can make, mostly to run tests. For paths it asks the resolver; it
reaches `introspection` directly, and the cable without a driver. Its arrow comes from outside
because programs can't use it: only the PC does, over the cable or, in the emulator, a socket.

The diagram shows the whole design. What has a dashed border isn't built yet, and may
still change. The filled drivers are those of the [emulator](emulator.md); the
[Nano](nano.md) has only those of the I2C bus, the clock and the NVRAM. Of the userland, only small test programs exist, in the emulator.

The POSIX layer is only for software ported from other systems. The system's own programs call
the kernel directly, and use POSIX only inside a ported library.

[Kshell](../user/kshell.md) isn't in the diagram: it is beside the kernel, for when something is
wrong, and needs no program to work.

There are two kinds of page: [How it works](#how-it-works) describes in words, and
[Headers](#headers) is the reference, function by function.

## How it works

Descriptions, in words. Drivers, Parts and PC link also have the reference of their headers,
at the end of the page.

- [Emulator](emulator.md): the kernel as a Linux program: running it, crashes, tests
- [Nano](nano.md): the kernel on the board: building, flashing, tests
- [Drivers](drivers.md): how the kernel reaches the hardware, and how to write a driver
- [Parts](parts.md): every driver and module in one list, with its status, errors, values and actions
- [Kernel calls](calls.md): what programs ask of the kernel, by number
- [Kshell's code](kernel-kshell.md): how kshell opens, its parts, and how to add a command
- [PC link](pc-link.md): how a program on a PC talks to the kernel; only in the emulator yet
- [PC scripts](pc-tool.md): the Python package with which scripts and tests use the PC link

## Headers

The reference of the kernel's C headers: what each is for, how it behaves, and its functions
one by one.

### Drivers

What all drivers share, and one header for each type of device.

- [driver.h](drivers.md#driverh): what all drivers share
- [screen.h](drivers.md#screenh): modes, palette, copying rectangles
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
- [resolver.h](resolver.md): finds what a path leads to
- [view.h](view.md): how a module describes what it has, so that it is found by path
- [introspection.h](introspection.md): only for debugging: the state, values and actions of the drivers and modules, for programs
- [pc-link.h](pc-link.md#pc-linkh): the board's side of the PC link

### Other headers

What the drivers and modules are built on, and the programs.

- [platform.h](platform.md): what the kernel asks of the hardware or PC it runs on
- [log.h](kernel-log.md): the lines the kernel writes, and how to write one
- [part.h](parts.md#parth): registering a driver or module, its status and its actions
- [value.h](parts.md#valueh): the tables of values
- [volume.h](volume.md): files and folders: the interface of all file systems, and the FAT code
- [program.h](kernel-programs.md): starting, stopping and pausing programs, and how they ended
- [packet.h](pc-link.md#packeth): the packets of the PC link: building and finding them
- [connection.h](pc-link.md#connectionh): the PC link's connection: messages that arrive once and in order
