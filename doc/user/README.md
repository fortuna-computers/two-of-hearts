# User documentation

How Two of Hearts behaves and how to use it, in words. The kernel's C headers are in
[Internals](../internals/README.md#headers).

When it is turned on, the computer opens [the shell](shell.md), in full screen, in the home folder, `/home`, which is on
[the SD card](cards.md#the-home-folder), or in `/` without a card:

![screenshot: the shell's prompt after the start](img/start.png)

It always comes back: after `exit`, or a crash, a new shell opens. If that fails 3 times in a row, the screen says why, and a
key tries again. [A setting](settings.md#what-opens-at-the-start) opens another program in its place.

- [SD cards](cards.md): putting them in, taking them out, and what the messages mean
- [USB keyboards and mice](usb.md): plugging them in, hubs, and what is ignored
- [Settings](settings.md): where what you choose is kept, going back to the defaults, and correcting a file
- [Bluetooth](bluetooth.md): what to do when the computer has no keyboard
- [Kshell](kshell.md): the small shell that looks inside the kernel, for when something is wrong
- [play](play.md): plays sound files: WAV, MP3, MOD, XM and MIDI
- [terminal](terminal.md): opens a text program in full screen, and gives it the keys and the mouse
- [shell](shell.md): reads lines and runs programs, with pipes, files and wildcards
- [sh](sh.md): the Unix shell that ported programs call, and their scripts
- [Shell tools](tools.md): `ls`, `grep`, `sed`, `sort` and the other small programs of a Unix
- [db](db.md): shows, changes and watches databases, such as settings and TOML files
- [vi](vi.md): the editor of Unix, with filters and commands of the shell
- [PC tool](pc-link.md): the log, drivers and modules of a running emulator, from the PC
- [Two of Hearts API calls](api.md): all that a program can ask of the system, built or only planned
