# Emulator

The kernel running on a Linux PC as an ordinary program. It is the same `kernel/` as on
the board, over the PC's version of the [platform interface](platform.md), in
`platform/pc/`. So far it has a [screen](#screen), a keyboard, a mouse, a
[clock and NVRAM](#clock-and-nvram), [sound](#sound), an [SD card](#sd-card), a
[network](#network), [Wi-Fi](#wi-fi) and [Bluetooth](#bluetooth), and no other devices. It
can start one [program](#programs), given in the command line.

## Starting and stopping

```sh
make run               # builds and starts it
make run DIR=/tmp/two  # with another folder
make run WINDOW=1      # with a window
make run CARD=files    # with another folder as the SD card, or an image
make run NO_CARD=1     # without an SD card
make run NO_KEYBOARD=1 # without a keyboard
make run NO_INIT=1     # doesn't start init
make run ROM=other.img # with other files in /rom
make run SOUND_FILE=sound.wav # writes the sound to a file
make run PROGRAM=hello # starts a program
make run PORT_OFFSET=9000 # moves the low network ports
```

The [log](kernel-log.md) goes to the terminal:

```
0.000 platform: PC, 32 MB, folder /home/ana/.two-of-hearts
0.000 kernel: Two of Hearts 62afaea
0.000 sd: the card is the folder /home/ana/.two-of-hearts/sd
0.000 rom: 1 file, 315 bytes, version 62afaea
0.000 drivers: graphics: added PC screen
0.000 drivers: graphics: started (0 ms)
0.000 drivers: keyboard: added PC keyboard
0.000 drivers: keyboard: started (0 ms)
0.000 drivers: mouse: added PC mouse
0.000 drivers: mouse: started (0 ms)
0.000 drivers: rtc: added PC clock
0.000 drivers: rtc: started (0 ms)
0.000 drivers: nvram: added PC NVRAM
0.000 drivers: nvram: started (0 ms)
0.000 drivers: sound: added PC sound
0.000 drivers: sound: started (0 ms)
0.000 drivers: sd: started (0 ms)
0.000 drivers: network: added PC network
0.000 drivers: network: started (0 ms)
0.000 drivers: wifi: added PC Wi-Fi
0.000 drivers: wifi: started (0 ms)
0.000 fs: sd: mounted, folder, 117 GB
0.000 kernel: started
^C1.426 drivers: wifi: removed PC Wi-Fi
1.426 drivers: network: removed PC network
1.426 drivers: sound: removed PC sound
1.426 drivers: nvram: removed PC NVRAM
1.426 drivers: rtc: removed PC clock
1.426 drivers: mouse: removed PC mouse
1.426 drivers: keyboard: removed PC keyboard
1.426 drivers: graphics: removed PC screen
1.426 kernel: stopped
```

Ctrl-C, or SIGTERM, stops the programs, the [drivers](drivers.md) and then the emulator, with status 0. A second Ctrl-C while it is stopping
ends it at once. `kill -9` is the power cut.

Ctrl-\, or SIGQUIT, opens [kshell](../user/kshell.md). From a script,
`kill -QUIT` does it, and kshell reads its commands from the standard input.

When the computer is [turned off](system.md#devpower), for example by kshell's `off`, the emulator ends in the same way, with
status 0. Then the first Ctrl-C does nothing, and the second one ends it at once.

A restart runs the same program again from zero, with the same options and process number.

## Options

The program is `build/pc/emulator`.

- `--dir PATH`: the emulator's folder.
- `--card PATH`: the folder or the image file that is the [SD card](#sd-card). Without it, the
  folder `sd` in the emulator's folder.
- `--no-card`: no SD card. Not together with `--card`.
- `--rom FILE`: the [image of `/rom`](rom.md). Without it, `rom.img` beside the program.
- `--sound-file FILE`: also writes the [sound](#sound) to this WAV file.
- `--program FILE`: starts this [program](#programs).
- `--port-offset N`: what the [network](#network) adds to the ports 1 to 1023: 8000 if not
  given, 0 for none, or 1023 to 64512.
- `--window`: opens the [window](#window), and plays the sound on the PC's speakers.
- `--no-framebuffer`: the [screen](#screen) behaves as one whose framebuffer the CPU can't
  reach.
- `--no-net-clock`: doesn't ask the internet for the [time](net.md#the-clock-from-the-internet), whatever the settings
  say. For tests.
- `--no-keyboard`: leaves out the PC's keyboard, also in the window. The kernel then [searches for a Bluetooth
  one](bluetooth.md#the-start-without-a-keyboard): 3 s later it pairs with `Test simple keyboard`, on which nothing types.
- `--no-init`: doesn't start the first program, [`/rom/bin/init`](init.md), for what needs the keyboard and the screen for
  itself. `do init start` still starts it.
- `--help`: shows the options.

A wrong option ends it with status 2; a folder, a card, an image of `/rom` or a sound file it
can't use, with status 1. So does a window that can't open.

## The folder

Each emulator has a folder for what belongs to it: `~/.two-of-hearts`, unless `--dir` says
another. It is created if missing, but not the folders above it.

The file `lock` in it holds the process number of the emulator that is using it. A second
emulator in the same folder is refused, so to run several, give each its own. The lock
ends with the program, also after `kill -9`; the file stays, and does no harm.

The file `link` is a socket, the emulator's [cable](#the-link).

It also has what the computer keeps while it is off: `rtc` and `nvram/` (see
[Clock and NVRAM](#clock-and-nvram)), and `sd/`, the files of the [SD card](#sd-card). Deleting
the folder gives a new computer, and deletes those files too.

## The link

The socket `link` in the emulator's folder is what the Type-C cable is on the board: a program
on the PC connects to it to follow the log, to use kshell, and to make [requests](pc-link.md) to
the kernel. It is always there.
[scripts/pc-link.py](../user/pc-link.md) is such a program, and so are [scripts](pc-tool.md) made with
its package. By hand:

```sh
socat - UNIX:$HOME/.two-of-hearts/link
```

- **From the emulator** comes all that the terminal shows from then on, also the report of a
  crash. What was written before isn't repeated.
- **To the emulator** go keys, as those typed in the terminal. Ctrl-\ opens
  [kshell](../user/kshell.md), and an open kshell reads the others. (`socat` as above sends
  only whole lines, and Ctrl-\ ends it instead.)
- **The packets of the [PC link](pc-link.md)** go both ways between that text, and never show in
  the terminal. A program that doesn't use them gets none.
- **One user at a time.** Another one can connect, but gets nothing until the first leaves.
- **What a user sent before leaving is still read**, also if the kernel writes something before it
  has read it: so a PC's goodbye isn't lost.
- **A user who doesn't read** is cut off after a second, so that it never stops the kernel. That
  is once the socket is full, usually with some hundred KB.
- Only the PC's user who started the emulator can connect.
- A restart of the emulator closes the connection. The file stays after the end, and refuses
  connections; the next start replaces it.

If the socket can't be made, the emulator doesn't start, and ends with status 1.

## Screen

The emulated screen is only memory, driven by the driver `graphics` through `graphics.h` as any
other (see [Drivers](drivers.md)). It has every call of that header.

- Modes: 960x540, 800x600, 848x480 and 320x240, the [game mode](#the-game-mode), with 256 colors
  and one or two pictures. The monitor accepts them all. Each has a framebuffer, two pictures and
  a palette that changes, and all but 320x240 have the
  [game rectangle](drivers.md#graphics_set_game_rectangle).
- With `--no-framebuffer` it behaves as a separate video card, to test the drawing for one:
  no mode has a framebuffer, and `graphics_set_mode` gives no address. The window and
  [screenshots](#screenshots) show the picture as usual, and the text mode works.
- Colors are rounded to 12 bits, as on the board.
- There are 60 frames a second. A new palette or another picture shows from the next one.
  A busy PC may lose frames.
- Each of the two pictures takes 518 KB of the 32 MB, from the first mode that has it, and never
  moves nor is freed. The palette, 512 bytes, has the Nano's format and is there from the start.
- Copies and fills run at full speed.
- The [text mode](drivers.md#the-text-mode) is drawn from the grid of characters when the screen
  is looked at, in the window and in [screenshots](#screenshots), so it also works with
  `--no-framebuffer`. The cursor shows and hides every 500 ms. `graphics_close_text` always keeps
  the picture. Its crash calls work also if no mode was set, with 960x540, and if the crash came
  while the mode was changing.

### The game mode

320x240 is shown at 2x, each pixel as 2x2. The signal, which is what the monitor gets, depends on
the one that is on:

| Signal before | Signal | The picture in it |
|---|---|---|
| none yet | 960x540 | at x = 160, y = 30 |
| 960x540 | 960x540 | at x = 160, y = 30 |
| 848x480 | 848x480 | at x = 104, y = 0 |
| 800x600 | 640x480 | fills it |
| 640x480 | 640x480 | fills it |

Beside the picture it is black. Every other mode has a signal of its own size, and 640x480 isn't a
mode. The signal is remembered when the driver restarts, so a game comes back as it was.

The window, `make screenshot` and the text mode, also after a crash, have the size of the signal:
89x32 characters at 640x480. To see both shapes, set 960x540 or 800x600 first.

## Window

`make run WINDOW=1`, or `--window`, shows the screen in a window and connects the PC's
keyboard, mouse and [speakers](#sound). Everything else is the same without it: the keyboard and the mouse
also exist then, but nobody moves them.

It needs SDL3 when the emulator is built. Without it, all the rest works, and `--window`
ends with status 2 and says so. `make SDL3= BUILD=build/pc-no-sdl` builds without it on
purpose.

- It opens at twice the screen's size if that fits. Resizing it keeps the proportions,
  with black borders. Before the first mode it is black.
- **Keyboard**: the keys go to the emulator while the window has the focus. Losing it
  releases the keys and buttons that are held.
- **Mouse**: a click in the window captures it, and isn't sent. Ctrl+Alt+G or losing the
  focus releases it. Until it is captured nothing is sent.
- Ctrl+Shift+F11 takes a [screenshot](#screenshots), and Ctrl+Shift+F12 opens
  [kshell](../user/kshell.md). These keys and the G of Ctrl+Alt+G don't reach
  the emulator.
- The keyboard's lights that are on show in the title: `[Num]`, `[Caps]`, `[Scroll]`.
- Closing it stops the emulator, as Ctrl-C does.
- A restart closes it and opens it again at the same place and size. Under Wayland, only
  the size.
- After a kernel crash the last picture stays, or [kshell's](../user/kshell.md#after-a-kernel-crash)
  if there is a terminal, with the kernel's threads stopped, until the window is closed or
  Ctrl-C. The status is 134, as without the window.

## SD card

The card is a folder of the PC or an image file, and the module [fs](fs.md) mounts it as `sd`:

| Command | Card |
|---|---|
| `make run` | the folder `sd` in the emulator's folder, made if missing |
| `make run CARD=files` | another folder, which must exist |
| `make run CARD=card.img` | an image |
| `make run NO_CARD=1` | none |

### A folder

Its files are ordinary files of the PC, which anybody may read and change there while the
emulator runs. What is changed on either side is seen at once on the other. But who
[subscribed](database.md#hearing-of-changes) to a folder doesn't hear of what the PC changes in it.

It behaves as a card, so capitals don't matter and the same names are refused
([Names](folder.md#names)). `platform/pc/card-folder.c` does it, as a [tree](tree.md) below fs. What is different:

- **There are no sectors**, so the driver `sd` has an empty slot. What needs a real card needs an
  image.
- **It can't be taken out**, only unmounted by hand, and never needs a repair.
- **Links** are symbolic links. The emulator never follows one by itself, so none leads a program
  out of the folder. They can't have marks (`ERROR_NOT_SUPPORTED`).
- **The marks** are the PC's permissions: `read_only` is a file that its owner can't write, and
  `executable` one that its owner can execute.
- In a folder with the mark `read_only` nothing can be created, removed or renamed.
- If the emulator can't write to the card's folder itself, the card is read-only.
- **Names** have at most 255 bytes, so fewer than 255 letters if some have accents.
- **Dates** are exact, and come from the emulator's clock. Only the date of a folder also changes,
  to the PC's time, when something is created, removed or renamed in it.
- **The free space** is that of the PC's disk.
- **Replacing all the contents** of a file writes over it in place, after making sure that they fit. It
  stays the same file for the PC's programs, but if the emulator is killed in the middle, or the
  PC's disk fails, a part may be new and the rest old.
- **Two files that differ only in capitals**, which only the PC can make: a list shows the first
  in the order of their bytes, and each can be opened by its exact name.
- **Hidden**: names that a card can't have, and what isn't a file, a folder or a link. A folder
  with only such things isn't empty.

The log says once what is hidden or not in lists:

```
0.504 sd: "a:b" can't be used: a card can't have this name
0.504 sd: "two" isn't in lists: "TWO" differs from it only in capitals
```

Only one emulator at a time can use a folder. A folder that can't be used ends the emulator with
status 1.

### An image

`make run CARD=card.img`, or `--card card.img`, puts in a card whose sectors are in that
file, driven through `disk.h` as any other (see [Drivers](drivers.md#diskh)).

The emulator doesn't create or format images. Linux does:

```sh
truncate -s 64M card.img
/usr/sbin/mkfs.fat -F 32 card.img
```

- **Taking it out**: move or rename the file. A file that comes to that path is a card put
  in. If it is another file, it is another card: the serial number is the file's inode, so
  a copy is another card too.
- **Read-only**: a file without write permission is a read-only card.
- **Writing** changes the file at once, so `kill -9` loses nothing. A flush waits for the
  PC's disk.
- **After a kernel crash** the [crash calls](drivers.md#crash_disk_describe) work on the same
  file. `crash_disk_describe` opens the file that is in the slot then. A write doesn't wait for
  the PC's disk.
- **Refused**, with status 1: anything but an ordinary file or a folder, an empty one, a size that isn't
  a multiple of 512 bytes, or an image that another emulator is using. If it comes to the
  slot later, the slot stays empty and the log says why.
- If the file doesn't exist, the emulator starts with an empty slot and an error in the log.

The driver `sd` has these [values](parts.md#values): `sectors` (0 without a card) and
`read_only`.

Never mount the image on the PC while the emulator uses it: both would write to it, and
destroy the files on it.

## Clock and NVRAM

Both are always there, driven through `rtc.h` and `nvram.h` as any other (see
[Drivers](drivers.md#rtch)). What they hold is in the emulator's folder, so it survives a
restart, the end of the emulator and `kill -9`.

**The clock** is the PC's plus a difference. Setting it changes the difference, never the
PC's clock. The file `rtc` has the difference in microseconds, then `trusted` or `lost`:

```
-815961600000000 trusted
```

- Without the file, it shows the PC's time, trusted.
- With a file it can't use, the clock has lost its time: it starts at 2000-01-01 00:00 UTC,
  not trusted, and an error in the log says why. The file stays as it is until the time is
  set.

**The NVRAM** is the folder `nvram/`, with one file for each value, which may be read,
changed or deleted by hand at any time.

- The file has the value's name. Bytes that aren't letters, digits, `_` or `-` become `%`
  and two hexadecimal digits: the value `wifi/home` is in `wifi%2Fhome`.
- An empty file counts as no value.
- `secrets-key` is the key of [`/settings/secrets`](settings.md#the-secrets). Without it they are lost.
- It is full at 16 KB, where each value counts 32 bytes more than its size.
- `.new` is a value being saved. One left behind by a power cut does no harm.

## Sound

Always there, driven through `sound.h` as any other (see [Drivers](drivers.md#soundh)), with
the Nano's format: 48,000 samples a second, one channel, pieces of 5 ms, of which it holds 6.

- It plays on the PC's speakers with the [window](#window), and silently without it. The
  pace is the same: it follows the PC's clock, not the speakers'.
- What is heard comes some 30 ms later, so that a busy PC doesn't break the sound. As the
  speakers' clock differs a little from the PC's, a piece may rarely be dropped, or 30 ms
  of silence put in.
- A PC without speakers is an error in the log, and the rest goes on.
- If the PC was too busy to end the pieces in time, the module gets 5 ms to deliver the next
  one before it counts as a gap.
- A new volume counts from the next piece.

`make run SOUND_FILE=sound.wav`, or `--sound-file sound.wav`, also writes what is played to a
WAV file, with or without the window: with the volume and the gaps, but nothing for the time
when nothing plays. It is replaced at each start, also after a restart of the emulator. After
`kill -9` it is still a good file, up to a second short. If the disk is full, or at 2 GB, an
error in the log says so and the file ends there.

`do sound tone` plays 1 kHz for half a second, also into the file, or says `something is playing`.
The module isn't told, and its calls wait until the tone ends.

The driver `sound` has these [values](parts.md#values):

- `volume`, from 0 to 100, which can be changed. That lasts until the driver restarts, and
  the module isn't told.
- `playing`.
- `gaps`: how many times a piece was missing since the driver started. More than 100 looks
  wrong.

## Network

Always there, driven through `network.h` as any other (see [Drivers](drivers.md#networkh)).
Names, TCP, UDP and ping go through the PC's own network. It has no IPv6.

- **It is reachable from outside.** A server or a UDP port that isn't opened at one address
  listens on all the PC's addresses, so other computers of the PC's network can reach it, as they would the board,
  unless the PC's firewall stops them.
- **Low ports.** Linux keeps the ports 1 to 1023 for the administrator, so 8000 is added to
  them: a server on port 80 is on port 8080 of the PC, and the log says so:

  ```
  0.437 network: port 80 is port 8080 of the PC
  ```

  Connecting or sending to `127.x.x.x` adds it too, so a program finds a server of the same
  emulator at port 80, and is told of port 80. Other addresses are never changed: port 80
  of another computer is port 80. A browser on the PC uses `http://localhost:8080`.
- A port of the emulator's 80 and its 8080 are the same port of the PC: the second one is
  in use.
- **Several emulators** can't serve the same port. Give each its own offset to run the same
  server in all of them. An emulator reaches another's low port only with the same offset,
  or by its real number.
- At most 32 connections, servers and UDP ports at once.
- The driver `network` has two [values](parts.md#values). `name` is the computer's name
  (`network_set_name`), which is only remembered, until the driver stops: no router hears
  of it. The list `connections` has all of the
  above and the pings, each with its `number`, `kind` (`tcp`, `server`, `udp`, `ping`),
  `port` (this side's, as asked for; 0: chosen by Linux), `connecting` and `failed`.
- After closing a connection, what was sent is still delivered, unless the other side sends
  more meanwhile: Linux then resets the connection.

### Names

The PC resolves them, so `/etc/hosts` and its name servers count. A search gives at most 8
IPv4 addresses. At most 8 searches at once, else `ERROR_NO_MEMORY`; one that was given up
still counts until the PC has answered it.

### Ping

Linux allows pings without special rights only to the groups in
`/proc/sys/net/ipv4/ping_group_range`. Where the emulator's isn't one of them, ping answers
`ERROR_NOT_SUPPORTED` and the log names that file. A ping takes one of the 32 places until
it is answered or cancelled.

### Interfaces and the cable

There are always two, `ethernet` and `wifi`, and both lead to the PC's connection.
`ethernet` starts connected, `wifi` doesn't.

- A connected one shows the PC's addresses: those of the interface of its default route,
  the gateway and the first IPv4 name server. What the PC doesn't have is zeros, and so is
  everything of a disconnected one.
- A fixed address (`network_set_interface`) is only remembered and shown: nothing changes on
  the PC or in where the traffic goes. A restart of the driver forgets it.
- [Wi-Fi](#wi-fi) connects and disconnects `wifi`. Tests do it to either one with
  `network_set_connected(NETWORK_ETHERNET, false)`, declared in `platform/pc/pc.h`. A
  restart of the driver keeps this.

With neither connected there is no connection, and only `127.x.x.x` can be reached:

- TCP connections to other addresses break, with `ERROR_NETWORK_CONNECTION_LOST`, or
  `ERROR_NETWORK_UNREACHABLE` if they weren't open yet, and so do pings. Calls on such a
  connection answer `ERROR_NETWORK_CONNECTION_LOST`.
- `connect`, `ping` and `send_to` to such an address answer `ERROR_NETWORK_UNREACHABLE`.
- Names are unreachable too, except `localhost`, addresses written as names, and the name
  of a `127.x.x.x` address.
- Servers and UDP ports stay open and work again afterwards. Visitors and messages from
  outside are thrown away.

While one of the two is connected, losing the other changes nothing for the connections.

## Wi-Fi

Always there, driven through `wifi.h` as any other (see [Drivers](drivers.md#wifih)). The
networks are invented, one for each result of joining:

| Name | Signal | Joining |
|---|---|---|
| `Hearts` | -45 | password `twoofhearts` |
| `Cafe` | -65 | no password; one that is given is ignored |
| `Neighbor` | -85 | every password is wrong |

Another password for `Hearts`, or none, is `ERROR_WIFI_WRONG_PASSWORD`, and any other name
is `ERROR_WIFI_NOT_IN_RANGE`.

- Joining takes half a second, and leaves the present network at once. Joining a network
  connects the [interface](#interfaces-and-the-cable) `wifi`, just after `joined_event`;
  leaving it, turning the radio off or losing it disconnects it.
- A search finds one network each 100 ms, in the table's order, and all of them again every
  second. Their signal varies by up to 3 dB.
- The country must be two capital letters. Nothing depends on it.
- A restart of the driver leaves the radio off, without a country.
- Tests lose the joined network with `wifi_drop()`, declared in `platform/pc/pc.h`.
- The log tells each network joined, left and dropped, never a password.

## Bluetooth

Always there, driven through `bluetooth.h` as any other (see
[Drivers](drivers.md#bluetoothh)). The module [bluetooth](bluetooth.md) turns its radio on at the start,
and searches and pairs in `/dev/bluetooth`. The peers are invented:

| Name | Address | Kind | Signal | Pairing |
|---|---|---|---|---|
| `Test keyboard` | `02:00:00:00:00:01` | keyboard | -50 | a number after 0.5 s, which it "types" by itself in 2 s |
| `Test mouse` | `02:00:00:00:00:02` | mouse | -60 | done in 0.5 s, without a number |
| `Test speaker` | `02:00:00:00:00:03` | other | -70 | `ERROR_BLUETOOTH_NOT_PAIRED` after 0.5 s |
| `Test simple keyboard` | `02:00:00:00:00:04` | keyboard | -30 | as the mouse: it can't type a number |

When the number is required, the mouse and the simple keyboard end with
`ERROR_BLUETOOTH_NO_NUMBER` after 0.5 s, and don't connect.

- A search reports one peer each 100 ms, first without its name and then with it, and all
  of them again every second. Connected peers aren't reported.
- Only a peer that a search has found since the radio was turned on can be paired, and not
  while it is connected.
- A paired keyboard or mouse is another device of its driver, with the peer's name,
  besides the PC's. The window moves only the PC's. Tests use `input_paired_key` and
  `input_paired_mouse_move`, declared in `platform/pc/pc.h`, for `Test keyboard` and
  `Test mouse`. Nothing types on `Test simple keyboard`.
- The list of `bluetooth_set_paired` holds 16 pairings. A peer in it connects 0.5 s after
  the radio is on. Its keys are the same in every run, so a pairing kept from an earlier one
  still works. An unknown address or wrong keys is a line in the log, and never connects.
- A restart of the driver leaves the radio off, with an empty list.
- Tests make the next pairing that starts fail, as with a wrong number, with
  `bt_fail_next_pairing()`.
- The log tells each peer connected and disconnected, and `bluetooth_connected_event` tells the module.

## Programs

Programs run through the [platform interface](platform.md#code_run), each in a kernel thread,
and are put in memory by the [same loader](platform.md#code_load) as on the Nano. They are compiled for the PC's processor, without
Linux's C library. Those in `test/programs/` are made by `make test`, one `.prog` file for each
`.c`, in `build/pc/test/programs/`.
The [shared libraries](platform.md#libraries) of the tests are in `test/libraries/`: `numbers.c` becomes `numbers.1`, beside the
programs. Which program uses which is in the `Makefile`, in `libraries-used`.
The [C library](c-library.md), which the system has in `/rom/lib`, is in `build/pc/lib/`.

One program can be started with the emulator, beside [init](init.md). `make run PROGRAM=hello`
builds and starts `test/programs/hello.c`; `--program FILE` starts any `.prog` file:

```
0.000 kernel: started
0.001 hello: Hello from a program
0.502 hello: Goodbye
0.502 program: hello (2) finished, result 0
```

Its only argument is its name. The emulator goes on when the program ends. If the file can't be read or isn't a program, the
log says why, and the emulator goes on too. After a restart the program starts again. See
[Programs](process.md) for how the kernel runs it, and [Kernel calls](calls.md) for
what it can ask.

- A program that crashes ends alone, and the emulator goes on. `addr2line` gives the function
  and the line; without it there is only the position in the file, such as `position 0x284`. In a library, its name
  follows, such as `of numbers.1`.
- Nothing stops a program from writing to the kernel's memory, except in
  [`make test-memory`](#memory-checks).
- An integer division by zero gives 0 on ARM, without a crash, and is a crash on Intel.
- The stack is at least 256 KB, so a program that needs more than it asked for may only fail on
  the board.

Signals of Linux take a thread out of its program, pause it there or interrupt it:

- `SIGURG` stops and pauses. Its handler has a stack of its own, since the program may have used all of its stack.
- `SIGRTMIN + 1` runs the program's function ([`code_interrupt`](platform.md#code_interrupt)). Its handler is on the
  program's stack, so the function can leave it by `longjmp`, and Linux keeps the registers of the calculation.
- In a call to the kernel both do nothing, and the program obeys when the call ends.

### In memory

`platform/pc/code.c` takes the memory from Linux, and gives each segment its permissions once the loader has filled
it in: the code can't be written, and the variables can't be run. The same for each library, also its code.

- Two segments with different permissions can't share a page, whose size is Linux's: such a file is
  refused, with a line in the log.
- A program never gets a function of the emulator or of Linux, even if it asks for one by its name. The only exceptions
  are the [memory checks](#memory-checks), whose names begin with `__asan_`.
- A copy of the file, and of each library's, stays open, in memory, while the program is loaded: `addr2line` and the
  [PC tool](pc-tool.md) read them.

The corrections that the loader knows, by processor:

| | the program's place | a symbol's address |
|---|---|---|
| x86-64 | `R_X86_64_RELATIVE` | `R_X86_64_64`, `R_X86_64_GLOB_DAT`, `R_X86_64_JUMP_SLOT` |
| AArch64 | `R_AARCH64_RELATIVE` | `R_AARCH64_ABS64`, `R_AARCH64_GLOB_DAT`, `R_AARCH64_JUMP_SLOT` |

### With gdb

`gdb` doesn't see programs by itself. To stop in one, stop first where the emulator is about to enter it, and give `gdb`
the program's file and its place:

```
gdb --args build/pc/emulator --program build/pc/test/programs/hello.prog
(gdb) handle SIG35 nostop noprint pass
(gdb) break call_below
(gdb) run
(gdb) add-symbol-file build/pc/test/programs/hello.prog -o code->parts[0].base
(gdb) break hello.c:main
(gdb) continue
```

Each load is in another place, so a program that starts again needs `add-symbol-file` again. `gdb` stops at a program's
crash; `continue` goes on, and the emulator handles it. It also stops each time a program is interrupted, unless it is
told not to: `handle SIG35 nostop noprint pass`.

## Screenshots

```sh
make screenshot               # of the emulator in ~/.two-of-hearts
make screenshot DIR=/tmp/two  # of the one in another folder
```

It prints the path of the picture: `screenshot.png` in the emulator's folder. It has one pixel for
each pixel of the signal, also in the [game mode](#the-game-mode), and replaces the one before. It
says so if no emulator is running there, or if no mode has been set yet.

Without `make`: send SIGUSR1 to the process whose number is in the file `lock`. The file
`screenshot.png` appears when complete; `screenshot.error` appears instead if there is no
picture, with the reason.

[`scripts/pc-link.py screenshot`](../user/pc-link.md#screenshots) also works on the Nano.

## Crashes

A kernel crash logs the reason, then the thread and the functions that led to it, and ends
the program with status 134. If the standard input is a terminal, and the emulator is in its
foreground, or if somebody is connected to the [link](#the-link),
[kshell](../user/kshell.md#after-a-kernel-crash) opens first, until Ctrl-C. Without a terminal
and a window, it is only until the link's user leaves. So tests and scripts, which have neither,
end at once. A memory fault, a stack that ran out and the misuse of a lock
are kernel crashes too.

```
0.000 kernel: CRASH: memory fault at 0x0
thread kernel, called from:
build/pc/emulator(+0x35c7) [0x562959e415c7]
build/pc/emulator(platform_halt+0x17) [0x562959e41667]
build/pc/emulator(kernel_crash+0xbe) [0x562959e40775]
build/pc/emulator(+0x2c76) [0x562959e40c76]
/lib/x86_64-linux-gnu/libc.so.6(+0x3fdef) [0x7fc6c3612def]
build/pc/emulator(write_to_null+0xf) [0x562959e404ff]
```

The first lines are the crash code itself. `static` functions appear only as an address;
[scripts/pc-link.py](../user/pc-link.md) adds their names, and this gives one:

```sh
addr2line -f -e build/pc/emulator 0x2c76
```

Under `gdb` it stops at the fault itself:

```sh
gdb -ex run build/pc/emulator
```

## Tests

```sh
make test          # all of them
make test-threads  # under ThreadSanitizer, without the crashes and the stuck programs
make test-memory   # with memory checks in the programs, without the kernel's crashes
make test-small    # with the memory of a small microcontroller, and its budget
make test-all      # these four and the board's
```

With glibc 2.44, ThreadSanitizer looks for the key of a `jmp_buf` where it no longer is, and would
end the emulator at its first `siglongjmp`; `platform/pc/tsan.c` puts the key there.

There are three kinds:

- **The kernel's own tests**, in `test/platform/`, `test/kernel/` and `test/kshell/`: only common
  code. Those with a mark for it also run on the [board](nano.md#which-tests-the-board-runs). `test/tests.txt` lists them, and the PC
  [sends each one](#how-a-test-runs) to an emulator.
- **The emulator's**, in `test/pc/`: only for the PC. Each is a program with its own `kernel_main`,
  or a script that runs such programs.
- **The user tests**, in `test/user/`: Python files that [use the whole system from the PC](pc-tool.md#user-tests), here
  and, those with a mark for it, on the board.

They run all at once, but of the first and the last kind only as many as the PC has cores, each with an empty
home folder, so they never touch
`~/.two-of-hearts`. The first two kinds start with `--no-card`, and those that need a card put it in themselves: do the
same when you run one of the second kind by hand. The window's tests use an SDL display that nobody sees, and speakers that
nobody hears. Those of the card's files make images with `mkfs.fat`, `mkfs.exfat`, `mkfs.ext4`
and `sfdisk`, and check them with `fsck` (Debian's `dosfstools`, `exfatprogs`, `e2fsprogs` and
`fdisk`). `test/make-rom.sh` makes the files of the [image](rom.md) that `rom`'s test reads. A test
passes if it prints `RESULT: ok` and ends with status 0 within 150 seconds: the limits are long, so that a busy PC reaches none.
The last line says how long the tests took, without the compiling.

To run some of the kernel's own tests by hand, each in a new emulator:

```sh
make test-build
scripts/pc-link.py test lock kshell-line
```

A new one is a file with a `kernel_main` that ends with `test_end()`, and a line in
`test/tests.txt`, with a [mark](nano.md#which-tests-the-board-runs) if the board should run it too. The build fails if the
line is missing. In its checks it must allow for one part more, `pc-link`, in the list of
[parts](parts.md). `test/test.h` has `CHECK` and the rest. A new one of the emulator's is a file in
`test/pc/`, and its name in the `Makefile`.

### How a test runs

The kernel has no tests inside. Each is a file, which the PC sends over the [PC link](pc-link.md#calls-for-tests) to a
normal emulator. The kernel loads it and runs it with its own rights, so it can call any function of the kernel that isn't
`static`.

- `make test-build` makes them: `build/pc/tests/test/kernel/ramdisk.test` comes from `test/kernel/ramdisk.c`.
- A test fits only the kernel it was built for, and any other refuses it. `make` changes all the files when the emulator
  changes, which takes well under a second.
- One runs at a time. It gets a thread with 16 KB of stack, and `loaded_test_end` ends it, called by `test_end`.
- After it, its thread, code and memory stay until the emulator ends.
- A crash report names its functions too.
- It needs nothing turned on: whoever has the PC link controls the computer anyway. Programs can't load tests.

Most tests start drivers and modules by themselves, so they need an **empty start**, in which only the PC link starts. The
log then says `kernel: only the PC link starts`. There are two ways to get one:

- The PC asks a running computer to [restart](pc-link.md#calls-for-tests) so. Only that start is empty: the one after it
  is normal again.
- With `TWO_OF_HEARTS_EMPTY=1` in the environment the emulator starts so. `scripts/pc-link.py test` does it.

After it, the PC can also ask for the rest of the OS, if no test has come. When such an emulator is stopped, it ends at
once, without stopping what a test had started.

```python
from pc_link import Emulator, kernel_tests

with Emulator.start("build/pc/emulator", "/tmp/two", ["--no-card"], empty=True) as computer:
    kernel_tests.run_test(computer, kernel_tests.find_file("build/pc/tests", "lock"))
```

How it is built:

- Each test is a shared library with its own file, `test/build/entry.c`, `test/check.c` and the other common ones. Its
  `kernel_main` is called `test_main` there. Linux finds the kernel's functions by their names
  (`platform/pc/test-load.c`).
- `scripts/make-tests.py` puts the emulator's build ID, which the linker makes, before each library.

### All the suites

`make test-all` builds every suite first, and flashes the board's. Then it runs the PC's one after the other and, at the
same time, the [board's](nano.md#tests), which must be connected. A suite that fails or doesn't
build doesn't stop the others. It shows the tests that failed and ends with the times:

```
test          all 67 passed, 22 s (built in 3 s)
test-threads  all 61 passed, 37 s (built in 2 s)
test-memory   all 66 passed, 21 s (built in 2 s)
test-small    all 2 passed, 2 s (built in 1 s)
nano-test     all 50 passed, 75 s (built in 37 s, of which flashed in 22 s)
testing 85 s, building 48 s, total 133 s
```

- The seconds after `passed` are only of the tests.
- `testing` is from the first suite's start to the last one's end. Flashing counts as building.
- Testing should take at most 5 minutes. Passing that is no failure: after the times, a line says by how much,
  such as `over the limit: testing took 325 s, 25 s more than 300 s`. The board's tests have the same limit of
  their own, and [say so](nano.md#tests) under the line of their suite.
- All that each suite wrote is in `build/test-all/`, in `<suite>.build` and `<suite>.log`.

`make` compiles on all the cores. `make -j1` compiles one file at a time.
Run `make clean` by itself: together with another target, both would run at the same time.

### Memory checks

`make test-memory` compiles the programs so that they check each access to memory before
making it. One that touches memory that isn't its own ends as a crash, even if Linux would
let it:

```
crashed: write to 0x5581f20510: not the program's memory, in fill, draw.c:12
```

Its own are its variables, its constants (only to read) and its stack, as in
[`code_owns_memory`](platform.md#code_owns_memory). The kernel is compiled as always.

- It finds a program that touches the kernel's memory or another program's, writes to a
  constant, or goes past the end of all its variables.
- It doesn't find one that goes past the end of an array but stays inside its own memory.
- Memory accesses are about 15 times slower.

To run one program with the checks:

```sh
make run PROGRAM=hello BUILD=build/pc-memory MEMORY_CHECKS=1
```

### The memory budget

`make test-small` builds the emulator, in `build/pc-small`, with the limits of a small
microcontroller such as a Raspberry Pi Pico 2, which has 520 KB: those of `test/small/platform_limits.h`, in place of
[the emulator's own](platform.md#platform_limitsh). It has two tests.

`test/small/memory.sh` measures the memory of the idle kernel with a FAT32 card mounted, and fails if
it is more than the number of KB in `test/small/budget.txt`, 260: half of a Pico 2, so that the other half is for what
isn't counted here:

```
memory: 165 KB of 260 (static 80, stacks and heap 85)
```

- `static` is the variables of `kernel/`, `kshell/` and `third_party/`.
- `stacks and heap` is what is allocated from the start on, each stack with the size asked for.
- It doesn't count the platform and its drivers, FreeRTOS, or programs. Pointers have 64 bits here, so
  a microcontroller needs a little less.

When it fails it also lists the 10 largest variables. Then use less memory: only Andre raises
the budget.

`test/small/works.py` checks that this emulator still works: a program, the card, eight requests at
once over the [PC link](pc-link.md), [kshell](kernel-kshell.md), and restarts of the card's driver
and of the computer. It can't show that a stack is too small, because Linux gives each thread at
least 256 KB. The stacks' sizes come from what the Nano uses, which is in the comments of the file
with the limits.
