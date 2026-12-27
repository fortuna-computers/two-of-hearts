# Two of Hearts

The documentation of Two of Hearts, a homebrew computer with its own operating system.

There are two kinds of page. Most **describe** in words how the computer behaves or how it
works. The ones under **Headers** are the reference of the kernel's C headers: what each one
is for, and its functions one by one.

- [User documentation](user/README.md): how the computer behaves and how to use it
  - [SD cards](user/cards.md)
  - [Kshell](user/kshell.md)
- [Internals](internals/README.md): for whoever changes the system
  - [How it works](internals/README.md#how-it-works): descriptions
    - [Emulator](internals/emulator.md)
    - [Nano](internals/nano.md)
    - [Drivers](internals/drivers.md)
    - [Parts](internals/parts.md)
    - [Kernel calls](internals/calls.md)
    - [Kshell's code](internals/kernel-kshell.md)
  - [Headers](internals/README.md#headers): the reference, by header
    - [platform.h](internals/platform.md): the hardware or PC below the kernel
    - [log.h](internals/kernel-log.md): the kernel log
    - [driver.h and the device types](internals/drivers.md#headers)
    - [part.h](internals/parts.md#parth) and [value.h](internals/parts.md#valueh): drivers and
      modules in one list
    - [volume.h](internals/volume.md): files and folders
    - [fs.h](internals/fs.md): the files of the cards
    - [ramdisk.h](internals/ramdisk.md): the files of `/tmp`
    - [rom.h](internals/rom.md): the files of `/rom`
    - [program.h](internals/kernel-programs.md): the running programs
