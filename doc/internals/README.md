# Internals

How Two of Hearts works inside, for whoever changes it.

- [Platform interface](platform.md): what the kernel asks of the hardware or PC it runs on
- [Emulator](emulator.md): the kernel as a Linux program: running it, crashes, tests
- [Nano](nano.md): the kernel on the board: building, flashing, tests
- [Kernel log](kernel-log.md): the lines the kernel writes, and how to write one
- [Drivers](drivers.md): how the kernel reaches the hardware, and every driver interface
- [Parts](parts.md): every driver and module in one list, with its status, errors, values and actions
- [Volumes](volume.md): files and folders: the interface of all file systems, and the FAT code
- [Cards](fs.md): the module `fs`, which mounts the cards by itself
- [Files in memory](ramdisk.md): the module `ramdisk`, with the files of `/tmp`
- [Read-only files](rom.md): the module `rom`, with the files of `/rom`, and their image
- [Programs](kernel-programs.md): starting, stopping and pausing programs, and how they ended
- [Kernel calls](calls.md): what programs ask of the kernel, by number
- [Kshell's code](kernel-kshell.md): how kshell opens, its parts, and how to add a command
