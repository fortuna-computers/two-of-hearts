# Internals

How Two of Hearts works inside, for whoever changes it.

## How it works

Descriptions, in words. Drivers and Parts also have the reference of their headers, at the
end of the page.

- [Emulator](emulator.md): the kernel as a Linux program: running it, crashes, tests
- [Nano](nano.md): the kernel on the board: building, flashing, tests
- [Drivers](drivers.md): how the kernel reaches the hardware, and how to write a driver
- [Parts](parts.md): every driver and module in one list, with its status, errors, values and actions
- [Kernel calls](calls.md): what programs ask of the kernel, by number
- [Kshell's code](kernel-kshell.md): how kshell opens, its parts, and how to add a command

## Headers

The reference of the kernel's C headers: what each is for, how it behaves, and its functions
one by one.

- [platform.h](platform.md): what the kernel asks of the hardware or PC it runs on
- [log.h](kernel-log.md): the lines the kernel writes, and how to write one
- [driver.h and the device types](drivers.md#headers): every driver interface, such as
  `screen.h` and `disk.h`
- [part.h](parts.md#parth): registering a driver or module, its status and its actions
- [value.h](parts.md#valueh): the tables of values
- [volume.h](volume.md): files and folders: the interface of all file systems, and the FAT code
- [fs.h](fs.md): the module `fs`, which mounts the cards by itself
- [ramdisk.h](ramdisk.md): the module `ramdisk`, with the files of `/tmp`
- [rom.h](rom.md): the module `rom`, with the files of `/rom`, and their image
- [program.h](kernel-programs.md): starting, stopping and pausing programs, and how they ended
