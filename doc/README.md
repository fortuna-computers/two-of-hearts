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
    - [Drivers](internals/README.md#drivers)
      - [driver.h](internals/drivers.md#driverh): what all drivers share
      - [screen.h](internals/drivers.md#screenh): modes, palette, copying rectangles
      - [keyboard.h](internals/drivers.md#keyboardh): keys, lights
      - [mouse.h](internals/drivers.md#mouseh): movement, buttons, wheel
      - [disk.h](internals/drivers.md#diskh): sectors
      - [serial.h](internals/drivers.md#serialh): bytes in and out
      - [sound.h](internals/drivers.md#soundh): one stream of samples, volume
      - [network.h](internals/drivers.md#networkh): names, TCP, UDP, ping, interfaces
      - [wifi.h](internals/drivers.md#wifih): searching, joining and leaving networks
      - [bluetooth.h](internals/drivers.md#bluetoothh): searching and pairing
      - [rtc.h](internals/drivers.md#rtch): the clock that goes on while the computer is off
      - [nvram.h](internals/drivers.md#nvramh): small values that survive power-off
      - [i2c.h](internals/drivers.md#i2ch): exchanges with the chips on a bus
    - [Modules](internals/README.md#modules)
      - [fs.h](internals/fs.md): the files of the cards
      - [ramdisk.h](internals/ramdisk.md): the files of `/tmp`
      - [rom.h](internals/rom.md): the files of `/rom`
    - [Other headers](internals/README.md#other-headers)
      - [platform.h](internals/platform.md): the hardware or PC below the kernel
      - [log.h](internals/kernel-log.md): the kernel log
      - [part.h](internals/parts.md#parth): drivers and modules in one list
      - [value.h](internals/parts.md#valueh): the tables of their values
      - [volume.h](internals/volume.md): files and folders, in any file system
      - [program.h](internals/kernel-programs.md): the running programs
