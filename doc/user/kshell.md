# Kshell

A small shell beside the kernel, to look inside the computer when something is wrong. While
it is open the programs are paused, unless [`run`](#letting-the-programs-run) lets them go on for a
while; the kernel goes on.

In the [emulator](../internals/emulator.md) it shows the same on the computer's screen and in
the terminal, and takes keys from both. On the [Nano](../internals/nano.md#kshell) it shows on the monitor
and, over the cable, in a terminal of the PC.

```
Two of Hearts 62afaea, 0:12:31 since the start
The programs are paused until exit or run. help lists the commands.
Nothing looks wrong.
kshell> help
help [NAME]                  lists the commands, or explains one
check                        shows only what looks wrong
show [PART[.VALUE]]          shows the drivers and modules, or one
set PART.VALUE|PATH TEXT...  changes a value of a driver, module or database
do PART [ACTION] [WORD...]   runs an action of a driver or module
cd [PATH]                    goes to a folder, or to /
ls [PATH]                    shows what is in a folder
cat [-f] PATH                shows the text of a file, stream or database
hexdump PATH [START]         shows the bytes of a file, block or stream
write PATH TEXT...           adds a line to a file, or sends a text to a stream
edit PATH                    opens the editor, for a file or database
unset PATH KEY               removes a value of a database
cp [-f] FROM TO              copies a file or folder; -f replaces without asking
mv [-f] FROM TO              moves or renames a file or folder
rm PATH                      removes a file, a link or an empty folder
mkdir PATH                   creates a folder
ps [NUMBER]                  shows the programs, or one
tasks                        shows the kernel's threads and the programs'
heap                         shows how much memory is free
ram ADDRESS [BYTES]          shows what is in the memory
wram ADDRESS BYTE...         changes up to 16 bytes of the memory
run [MS]                     lets the programs run, for a time or until a key
kill NUMBER                  ends a program
wifi [WHAT] [NAME...]        shows the Wi-Fi; also wifi scan, wifi join NAME, wifi forget NAME
ping NAME                    asks another computer for an answer, once a second
pair [list|forget] [NAME]    pairs a Bluetooth device, lists or forgets them
format [-y] CARD [fat32|exfat]  erases a card, and restarts; -y doesn't ask
date [DATE] [TIME]           shows the date and time, or sets them
log                          shows the kernel's log
restart                      restarts the computer
off                          closes everything, so that the power can be turned off
exit                         leaves kshell, and the programs go on
kshell>
```

## Opening and closing

- In the emulator: Ctrl-\ in the terminal or over its [socket](../internals/emulator.md#the-link),
  or Ctrl+Shift+F12 in the window.
- On the Nano: the button BOOT, or Ctrl-\ in `make nano-kshell`.
- `exit`, or Ctrl-D on an empty line, closes it.

[scripts/pc-link.py](pc-link.md#kshell) runs its commands from a terminal or a script of the PC.

### Without a keyboard

If the computer has no keyboard, kshell shows what to do to [connect a Bluetooth one](bluetooth.md#without-a-keyboard), on
the computer's own screen, and the prompt comes when the keyboard is there:

![screenshot: kshell opened without a keyboard. It asks for a Bluetooth keyboard in pairing mode, then says "Keyboard connected." and shows the prompt](img/kshell-no-keyboard.png)

- This also begins the search again, if it had ended: after a keyboard was lost, open kshell with BOOT.
- A key typed in the terminal of a PC gives the prompt at once. The search goes on.
- With Bluetooth off, the prompt comes at once.

### The log

The log doesn't show while kshell is open. On closing, the lines from meanwhile appear. If
there were too many to keep, the oldest are missing, and a line says how many.

## After a kernel crash

When the kernel crashes in an emulator that was started from a terminal, kshell opens by itself,
on the terminal and on the screen. It also does if a program is connected to the emulator's
[link](../internals/emulator.md#the-link).

On the Nano the reason shows on the monitor by itself, with `Press a key in the PC's terminal for kshell.` A key in
`make nano-kshell` then opens kshell there and on the monitor. If the crash came before the first picture, or
while the video mode was changing, the monitor has no signal, and all is only in the PC's terminal.

```
Two of Hearts 62afaea, 0:12:31 since the start
The kernel crashed: memory fault at 0x8
In the thread sound
All else has stopped. restart starts again; help lists the commands.
Nothing looks wrong.
kshell>
```

- The keys come only from the terminal or the link.
- All that only looks works: `show`, `check`, `log`, `ps`, `tasks`, `heap`, `ram`, and also
  `wram` and [`format`](#formatting-a-card).
- `exit`, `off`, `run`, `kill`, `pair`, `date`, all that works with [paths](#files-and-other-resources), most actions of `do` and
  most changes of `set` say `not after a crash`, and Tab completes no paths.
- Where a list or a text was damaged, `show` says so, and `ps 12` says `damaged from here on`.
- `restart` starts the computer again. In the emulator, Ctrl-C or closing the window ends it.
- The functions that led to the crash are only in the terminal, above kshell.

If kshell itself crashes, it says `kshell crashed too`. Then the emulator ends, and the Nano needs
a reset.

## When something is stuck

If a command, or opening or closing kshell, takes over 5 seconds, a line asks what to do:

```
show is taking long. w waits 5 s more, c crashes the kernel to look inside
```

- `w` waits, and asks again after 5 seconds.
- `c` is a [kernel crash](#after-a-kernel-crash). There kshell waits for nobody, so the command
  that was stuck may work. The only way back is `restart`.
- If it ends meanwhile, the question goes away.

Some commands show in a line how far they are. Then the question comes only if that hasn't changed
for 5 seconds, and goes away when it does. Ctrl-C cancels such a command, and Esc too where the line says so; in the terminal where the
emulator was started, Ctrl-C ends the emulator instead.

What was typed before the question appeared is lost. While kshell opens or closes, the question
is only in the terminal.

## Commands

| Command | What it does |
|---|---|
| `help` | lists the commands |
| `help NAME` | explains one |
| `check` | shows [only what looks wrong](#what-looks-wrong) |
| `show` | lists the [drivers and modules](#drivers-and-modules) |
| `show sound` | shows the values and actions of one |
| `show sound.volume` | shows one value, and what it can be |
| `set sound.volume 40` | changes a value |
| `set /sd/game.toml score 100` | changes a [value of a database](#changing-a-value) |
| `unset /sd/game.toml score` | removes it |
| `do sound` | lists the actions of one |
| `do sound restart` | runs an action |
| `set /dev/audio/settings volume 40` | changes the [volume](settings.md#the-volume), and keeps it |
| `set input.layout br` | changes the [layout of the keyboard](settings.md#the-keyboard-and-the-mouse), and keeps it |
| `do audio note 0 60 500` | plays a [note](#drivers-and-modules), here a piano for 500 ms |
| `cd /sd/music` | goes to a [folder](#files-and-other-resources) |
| `cd` | goes to `/` |
| `ls` | shows what is in the current folder |
| `ls /sd/music` | shows what is in another one, or one file |
| `cat notes.txt` | shows the [text](#reading) of a file, stream or database |
| `cat -f notes.txt` | the same, also if it isn't text |
| `hexdump song.mp3 0x6800` | shows the [bytes](#bytes), from the start or from there |
| `write notes.txt "buy milk"` | [adds a line](#writing) to a file, or sends a text to a stream |
| `edit notes.txt` | opens the [editor](#the-editor), for a file or database |
| `cp notes.txt /tmp` | [copies](#copying-and-moving) a file or a whole folder |
| `mv notes.txt old.txt` | moves it, or gives it another name |
| `cp -f a.txt b.txt` | the same, and replaces what is there without asking; also `mv -f` |
| `rm notes.txt` | [removes](#removing-and-creating) a file, a link or an empty folder |
| `mkdir music` | creates a folder |
| `ps` | lists the [programs](#programs-and-threads) |
| `ps 12` | shows one |
| `run 2000` | lets the programs [run](#letting-the-programs-run) for 2000 ms |
| `run` | lets them run until a key is pressed |
| `kill 12` | [ends](#programs-and-threads) a program |
| `pair` | [pairs](bluetooth.md#pairing-in-kshell) a Bluetooth keyboard or mouse |
| `pair list` | lists what is paired |
| `pair forget "Rii RK302"` | forgets one, by its name or address |
| `format sd` | [erases the card](#formatting-a-card), and restarts the computer |
| `format -y sd exfat` | the same, without asking, as exFAT |
| `tasks` | lists the [threads](#programs-and-threads) |
| `wifi` | shows the [Wi-Fi](#wi-fi): the network and the known ones |
| `wifi scan` | searches for networks |
| `wifi join home` | joins one |
| `wifi forget home` | forgets one |
| `ping example.com` | shows whether another computer [answers](#ping) |
| `heap` | shows how much [memory](#memory) is free |
| `ram 480010a0 64` | shows what is in the memory |
| `wram 480010a0 1 ff` | changes it |
| `date` | shows the [date and time](#date-and-time) |
| `date 2026-12-28 14:30` | sets them |
| `log` | shows the kernel's log, from its end |
| `restart` | stops everything and starts the computer again. `restart empty`: without drivers and programs, [for a test](../internals/emulator.md#how-a-test-runs) |
| `off` | ends the programs and saves everything, without asking. The monitor then says that you can turn off the power; the emulator ends |
| `exit` | leaves kshell |

A word with spaces goes between quotes: `"two words"`. Inside them, `\"` is a quote.

## Colors

A color never says something alone: the word is there too. A script's answer has none.

| Color | What it shows |
|---|---|
| red | an error, something that failed or looks wrong; the prompt after a crash |
| yellow | it works, but look at it: errors and restarts in `show`, `paused` and a wait for a lock in `ps 12`, `no answer` to a ping |
| green | it works, is done or connected; the prompt; executable files |
| white | the name that a line is about |
| blue | folders |
| cyan | links; who wrote a line of the log |
| brown | streams and blocks |
| magenta | databases |
| dark gray | what matters less: headings, the time of a line of the log, the labels of `ps 12`, what `ls` says after a name |

## Drivers and modules

`show` has a line for each, drivers first, with its errors and restarts since the computer
started. One that failed is in red, with the reason:

```
sound     working         0 errors      0 restarts
sd        working        40 errors     40 restarts  last: not answering, 3 min ago
wifi      failed          1 error       0 restarts  why: not answering  last: ...
```

`show sound` has a line for each value. `*` marks those that can be changed, and red those
that don't look normal. Below them are the actions, as they are typed:

```
* volume           100      in percent, until the driver restarts
  playing          no
  gaps             140      normally at most 100; times that a piece was missing...
  state            working
  ...
  devices          1 item   what it found
      name PC sound

  do sound tone  plays 1 kHz for half a second
  do sound restart  also one that has failed, and those that use it
```

Here `gaps` would be in red. Words in capitals after an action are its arguments; all
are needed. For example, `do audio note INSTRUMENT KEY MS` plays an instrument of
MIDI (0 is a piano, 128 the beep; key 60 is middle C), and `do audio drum KEY` a drum, such as 38, the
snare ([the lists](../internals/audio.md#the-ready-made-instruments)). A list, such as the open connections, shows one line for each item, and stops
after 1,000.

`set` prints the value read again after the change, which may not be exactly what was asked
for. A change lasts until the driver or the computer restarts. With a path, `set` changes a
[value of a database](#changing-a-value).

`do` prints the action's answer, or `ok`.

## Files and other resources

`cd` goes to a folder, and the prompt then shows it. A path that doesn't begin with `/` starts there.
The folder is still the same when kshell is closed and opened again. In `/`, where kshell starts,
the prompt is only `kshell>`; of a long path it shows the end, after `...`.

```
kshell> cd /sd/music
kshell /sd/music> ls
link                               2026-12-28 14:31  best       -> /sd/music/2026
file            4,182,016          2026-12-28 14:31  song.mp3   read only
folder                             2026-12-28 14:30  two words
kshell /sd/music> cd "two words"
kshell /sd/music/two words> cd ..
kshell /sd/music>
```

`ls` has a line for each thing in the folder, by name: its type, its size in bytes, when it was
changed, its name, and where it leads if it is a link. `executable` and `read only` are its marks.
What it doesn't have is left empty. Of something that isn't a folder, `ls` shows its own line. An
empty folder says `nothing here`.

- `.` is the current folder and `..` the one above. After a `cd` through a link, `..` goes back to
  where the link is, not to the folder above the one where it leads.
- `ls` of a link to a folder shows what is in that folder. Of a link to anything else, or to
  nothing, it shows the link.
- `ls` has no short form, and `*` means nothing.
- A control character in a name shows as `?`.
- If the current folder is removed, commands say that it isn't there, until a `cd` to another.
- Directly in `/` and `/dev` everything is called a folder, whatever it is, except the links `/bin`, `/lib` and
  `/home`. `ls` of the thing itself gives the right type.

### Reading

`cat` shows the text of a file, a database (as TOML) or a stream.

```
kshell /sd> cat notes.txt
buy milk
call Ana
kshell /sd> cat song.mp3
/sd/song.mp3: not text; cat -f shows it anyway, hexdump its bytes
```

- `-f` shows what isn't text too, with a `?` for each byte that isn't.
- Of a file longer than the [output](#long-output) it shows the beginning.
- With nothing to show it says `empty`, or `nothing waiting` for a stream.
- Of a stream it takes what is waiting now, and doesn't wait for more, since the programs are paused.
  Each message is a line. **What it takes is gone for the program that reads the stream**, unless
  the stream gives everything to each reader.
- When the output is full, what is left in the stream stays there for another `cat`.
- A command waits at most 10 seconds for something that takes long to open, such as a connection.
- A message over 4,096 bytes isn't taken, and neither is what comes after it.

### Bytes

`hexdump` shows the bytes of a file, a block, a database's text or what is waiting in a stream, as
`ram` does with the memory. The second word is where to start, in decimal, or hexadecimal with `0x`; a
stream has none. When the output is full, the last line says where to go on:

```
kshell /sd> hexdump notes.txt 4
00000004  6d 69 6c 6b 0a 63 61 6c 6c 20 41 6e 61 0a        milk.call Ana.
kshell /sd> hexdump song.mp3
00000000  49 44 33 03 00 00 00 00 0f 76 54 49 54 32 00 00  ID3......vTIT2..
...
goes on at 0x6800
```

### Writing

`write` adds a line at the end of a file, and creates the file if it isn't there. To a stream it sends
exactly the text, without a line end, as one message.

```
kshell /sd> write notes.txt "buy bread"
10 bytes written
```

If a stream is full, it says `no room now`: the programs that would read it are paused. It doesn't
write to databases that aren't files.

### The editor

`edit` opens a full-screen editor on a file, or on a database as TOML. One just types. The last row shows the
name, the line and column, how many lines there are, `*` if something isn't saved, and the main keys.

| Key | What it does |
|---|---|
| Ctrl-S | saves, and goes on |
| Ctrl-Q | leaves; asks first if something isn't saved |
| Ctrl-F, a text, Enter | searches after the cursor, and then from the top; Ctrl-F, Enter again: the next one |
| Ctrl-K | cuts the line; several in a row are cut together |
| Ctrl-U | pastes them above the cursor's line |
| arrows, Home, End, Page Up, Page Down | move |
| Backspace, Delete, Tab, Enter | as usual; a tab shows as up to 4 columns |

There is no undo. A long line doesn't wrap: `<` and `>` show that it goes on, and the view follows the cursor.

- A file that doesn't exist says `new file`, and is created at the first save. Its folder must exist.
- What can't be changed opens too, and says `read only`.
- It takes text of at most 1 MB, and not what `cat` calls `not text`. On the Nano, a key at the start of 1 MB takes
  14 to 39 ms, and saving it to the card up to half a second.
- In a [script](pc-link.md#kshell) it says `edit needs a person`. A script's command that comes while the editor is
  open is ignored, and the text stays.

**Saving a database** changes only the values that were edited, so one that changes by itself meanwhile stays right.
With a mistake in the text nothing is saved: the last row says `not saved: line 12 isn't valid TOML`, the cursor goes
to that line, and the text stays to be corrected. The same for a file that a program has open as a database.

Any other `.toml` or `.json` file is saved also with a mistake, and the last row says so: `saved, but line 12 isn't
valid TOML`.

**What can go wrong:**

- A save writes over the old file. A power cut in the middle of it may leave the file part old and part new. Only
  a file that a program has open as a database has the old text or the new one, never a mix.
- What isn't saved is lost if the computer stops, and also if a save gets [stuck](#when-something-is-stuck) and one
  answers `c`.
- If a longer text doesn't fit on the card, the save fails, and the old file stays whole.

### Changing a value

`set PATH KEY VALUE` changes one value of a database: a TOML or JSON file, or one that a module has. It is
saved at once, and what shows is the value read again, which may not be exactly what was asked for.

```
kshell /sd> set ./game.toml players/0/name "Ana Maria"
players/0/name is "Ana Maria"
kshell /sd> unset ./game.toml players/0/name
```

The path must have a `/`, or the word would be a driver or module: a file of the current folder is
`./game.toml`. It must exist. How a [key](../internals/database.md#keys) is written: `players/0` is the first
item of a list, and `players/-` a new one at its end.

A value keeps its type:

| It is | What it can be set to |
|---|---|
| true or false | `true`, `false`, `yes`, `no` |
| a whole number | another one, of 64 bits, also as `0x1f` |
| a decimal | any number |
| a text | anything |
| a list or an object | nothing: only the values inside it |

- A new key gets its type from how the value looks: `true` or `false`, a whole number, a decimal, or else a
  text. A whole number that is too large for 64 bits becomes a decimal. What a new key is inside of must exist.
- So `set` can't make a new text such as `40` or `true`, nor a null.
- A folder is a [database too](../internals/folder.md#a-folder-as-a-database): `set /sd song.mp3/read_only true`.
- If the file has a mistake, its line is shown, and nothing changes.

`unset PATH KEY` removes a value, with all that is inside it. In a folder it does nothing: that is for `rm`.

### Copying and moving

`cp FROM TO` copies a file, or a folder with all that is in it, and `mv FROM TO` moves it. If `TO` is a folder,
also through a link, it goes in there with its own name; otherwise `TO` is its new path.

```
kshell /sd> cp music /tmp
28.6 MB copied
kshell /sd> mv notes.txt old.txt
moved
kshell /sd> cp old.txt /tmp/notes.txt
Replace /tmp/notes.txt? y or n
```

- If something is there already, they ask. Any key but `y` leaves all as it was. With `-f` they don't ask. In a
  [script](pc-link.md#kshell), where nobody can answer, they replace only with `-f`.
- A folder with something in it is never replaced, nor a file by a folder or a folder by a file, also with `-f`.
- A copy that takes long shows how far it is: `cp: 43%, 12.3 of 28.6 MB. Ctrl-C cancels`. Under 10 MB it
  counts in KB. After a cancel, or an error, nothing is left of the copy, and the original is whole.
- While the line says `finishing`, it is too late to cancel, and Ctrl-C only says so. In a move of a folder to another
  device, that is when the originals are removed. With many files this can take over 5 seconds, and kshell asks
  whether it is [stuck](#when-something-is-stuck): `w` waits.
- `mv` within one device, such as the card, is at once for any size.
- `cp` of a link copies what it leads to, and `mv` moves the link.
- A `TO` that ends in `/` must be a folder that exists.
- `bad request` is something onto itself, or a folder into itself.

What exactly is copied, and what a power cut leaves, is in [copy.md](../internals/copy.md).

### Removing and creating

`rm` removes a file, a link or an empty folder, **without asking**. Of a link, what it leads to stays. A file
that is marked `read only` can't be removed until `set /sd song.mp3/read_only false`. `mkdir` creates a
folder, but not those above it. When they work, `unset`, `rm` and `mkdir` print nothing.

## Formatting a card

`format sd` writes an empty file system on the [card](cards.md). **Everything on it is lost.** It
asks first, and only the whole word `yes` is a yes:

```
kshell> format sd
sd is SD32G, 29.7 GB. Everything on it will be lost.
It will be FAT32. All programs end now, and the computer restarts afterwards.
Type yes to format: yes
format: 43%
sd is formatted, as FAT32.
Press a key in the terminal, or the reset button, to restart.
```

- A card of up to 32 GB becomes FAT32, and a larger one exFAT. `format sd fat32` and
  `format sd exfat` choose.
- After the `yes` the operating system ends, with all programs, and only kshell goes on. What wasn't
  saved is lost, and it can't be cancelled.
- The last key must come from the terminal or the link: the keyboards have ended too.
- It also works [after a kernel crash](#after-a-kernel-crash), so a card that crashes the computer at
  each start can be formatted without a PC.
- `-y` doesn't ask. In a [script](pc-link.md#kshell) it is needed, the result is the answer, and the
  script then gives `restart`.

These end the command before the question, and nothing changes:

| It says | Why |
|---|---|
| `no card can have this name; only sd` | there is only one slot |
| `there is no card in sd` | the slot is empty |
| `sd: not answering` | after a kernel crash on the Nano, also an empty slot |
| `sd is a folder of the PC` | the emulator's card is [a folder](../internals/emulator.md#sd-card), not an image |
| `sd is read-only` | |
| `sd is too small for FAT32` | 64 MB is enough, for both formats |
| `sd is too large for exFAT` | it has 2 TB or more |

And these come after the `yes`. The computer then restarts at a key too:

- `another card is in sd now: nothing was formatted`: it was swapped during the question.
- `sd: ERROR: nothing was formatted`: the card failed before anything was written.
- `sd: ERROR. It may be without a format now: format it again`: it failed later, or was taken out.

## Programs and threads

`ps` has a line for each program: its number, its name, the processor time it has used, and
the most it has ever used of its stack, in bytes. `ending` marks one that was stopped, or ended
itself, but isn't gone yet. The time is that of all its [threads](../internals/process.md#threads), and the stack that
of the main one. `kernel` marks a part of the kernel that is in the list because it can start programs, such as
`pc-link`, which does it for a PC: it can't be ended or paused.

```
number  name                                     time  stack used
     1  pc-link                                     -  -  kernel
     2  hello                                 0.013 s  9984 of 262144
```

`ps 12` shows what one program and each of its threads are doing:

```
number      12
name        player
time        3.120 s
state       running
memory      412 KB: 280 KB of code, variables and stacks, 132 KB in 2 pieces
open        /sd/song.wav         stream
            /shared/list         database, inherited
thread 1    main: 9984 of 262144 bytes of stack, 2.900 s
            waiting 40 s for the lock of /shared/list, held by process 15, thread 2
            at 0x178
thread 2    decode: 3120 of 65536 bytes of stack, 0.220 s
            has the lock of /sd/song.wav
            at 0x2f4
```

| Line | What it says |
|---|---|
| `state` | `running`; `paused`, only by [`/proc/12/pause`](../internals/process.md#pausing-one), not because kshell is open; or `ending` |
| `memory` | all that it has; the pieces are what it [asked for](../internals/process.md#more-memory) while it ran |
| `open` | what it has open, by the path that it opened it with, and as what: `stream`, `block`, `database`, or `keys` for a listing. `inherited`: it was opened by the program that started it. `(no path)`: it has none. `nothing`: it has nothing open |
| `thread` | its number and name (`main` for the first one), the most stack it has used, and its processor time |
| `waiting ... for` | what the thread waits for; `and 2 more` when it waits for several things at once. For a lock, who has it: a process and its thread, `this program`, or only a process when it is a part of the kernel |
| `sleeping for` | it sleeps |
| `has the lock of` | a [lock](../internals/process.md#locks) that the thread has, one line for each |
| `at` | where in the program's file the thread is, or in that of a library: `at 0x178 of numbers.1`. It is missing when that isn't known |

- A thread that doesn't wait has no line about it.
- The time of a wait is that of the present call only, so a program that calls again and again with a time limit
  never shows a long one. It includes the time spent in kshell.
- In a call to the library, the position is that of the library's function that made it, not of who called that
  function.
- [The PC tool](pc-link.md#kshell) shows the function and the line in place of the position.
- A part of the kernel has only `number`, `name`, `kernel yes` and `open`.
- At most 64 threads and 64 open things are listed, and then how many more there are.

`kill 12` ends a program, also one that is paused or stuck, and prints `12 ended`. If it isn't gone
after a second, it prints `12 is ending`.

The programs are also in `/proc`: `ls /proc` lists their numbers, `cat /proc/12/info` describes one
([its values](../internals/process.md#in-proc)), and `rm /proc/12` ends it, without waiting. `set /proc/12/settings priority low` makes it leave the processor to
the others ([its settings](../internals/process.md#settings)).

`tasks` has a line for each thread, the kernel's and the programs', those with the most
processor time first. `%` is that time as a part of the time since the start. The priority of a program is
`program low`, `program normal` or `program high`, all below the kernel's `low`.

```
name             priority                time       %  stack used
kshell-work      high                 0.021 s     0.1  7920 of 262144
```

A `-` is something that isn't known. Each of the two shows at most 64, and says how many more
there are.

## Letting the programs run

`run` lets the programs go on, and pauses them again, to see what they do between two looks:

```
kshell> run 2000
The programs ran for 2.003 s.
```

- The time is in milliseconds, from 1 to 3600000, which is an hour. Without it they run until a key
  is pressed.
- While they run, a line says so: `The programs are running. A key pauses them.` Any key does,
  also with a time, and does nothing else. Keys typed before that line are lost.
- Kshell keeps the screen, the keyboards and the terminal. What the programs write to the log is in
  `log`.
- In a [script](pc-link.md#kshell) it needs a time.

## Wi-Fi

`wifi scan` searches for 4 seconds, and shows the networks, the strongest first:

```
kshell> wifi scan
Hearts     -44 dBm  password  known
Cafe       -66 dBm  open
Neighbor   -85 dBm  password
```

-40 dBm is strong, -90 almost nothing. `wifi join` joins one, and leaves the present one:

```
kshell> wifi join Hearts
Connected: 192.168.0.12
```

- An open network isn't asked for a password. One that isn't found in 4 seconds is, since it may be hidden; Enter alone
  says that it has none.
- The password is asked for below the command, shows as `*`, and is erased at Enter. It isn't in the lines that Up brings back, nor in the log.
- The computer joins it again by itself from then on. If joining fails, the reason shows and the network isn't kept.
- Esc or Ctrl-C gives up, also while it is being joined.
- For a network that is known already, a new password is asked for. If it is refused, the old one stays. Esc while it is
  being tried only stops showing it: the computer goes on trying, and keeps the new password if it is right.
- A name with spaces needs quotes. Tab completes the names found by the last search, and the known ones.
- A [script](pc-link.md#kshell) can't join: the password would be in the PC's records.

`wifi` shows where the computer is, and the networks that it knows, with [their state](../internals/net.md#joining-a-network):

```
kshell> wifi
Hearts: connected, -46 dBm, 192.168.0.12

known networks:
Cafe    away
Hearts  connected, not saved
```

`not saved` is one that will be forgotten at the next start, such as when there is no card. `wifi forget Cafe` forgets one now.

With the radio off, the commands say how to turn it on: `set net.wifi_on yes`.

## Ping

`ping` asks another computer for an answer once a second, until Esc or Ctrl-C:

```
kshell> ping example.com
example.com: 93.184.216.34. Esc ends
12.4 ms
no answer
11.8 ms
3 sent, 2 answered: least 11.8 ms, average 12.1 ms, most 12.4 ms
```

- `no answer` is one that didn't come within a second.
- It takes a name or an address.
- In a [script](pc-link.md#kshell) it ends after 4.
- In the emulator, [Linux has to allow it](../internals/emulator.md#ping).

## Memory

`heap` shows the memory for programs and for most of the kernel's data: all of it, what is free,
and the largest free piece.

`ram ADDRESS` shows 256 bytes, or as many as are asked for, up to 65536. The address is
hexadecimal, and the number of bytes decimal, or hexadecimal with `0x`:

```
kshell> ram 480010a0 20
480010a0  54 77 6f 20 6f 66 20 48 65 61 72 74 73 00 00 00  Two of Hearts...
480010b0  00 00 00 01                                      ....
```

Where nothing can be read, the line says so. On the board that includes the registers.

`wram ADDRESS BYTE...` writes up to 16 bytes, in hexadecimal, and shows them before and after.
If one of them can't be written, such as in code and constants, none is. **Nothing else is
checked**: a wrong byte in the wrong place crashes the computer.

## Date and time

`date` shows them, and `date` with a date and a time sets them:

```
kshell> date
2026-01-01 00:03:12
nobody has set it since the start
kshell> date 2026-12-28 14:30
2026-12-28 14:30:00
```

- They are in the computer's time zone, as in `ls`. The zone is [a setting](settings.md#the-time-zone).
- The time can have seconds, `14:30:05`. The year goes from 1970 to 9999.
- The second line shows until the time is known: the clock's chip may lose it in a power cut.
- If the chip can't be set, `date` says why, and the time stays as it was.

## What looks wrong

`check` prints a line for each thing, in red, or `Nothing looks wrong.` It also runs by
itself when kshell opens. It looks at:

- drivers and modules that failed;
- their errors of the last 10 minutes;
- values that aren't normal, except inside lists;
- the free memory, if under 1 MB;
- the stacks of the kernel's threads, if one was ever over 90% full;
- the threads of the programs that wait for a lock, from 10 s on. The words after the thread are
  those of [`ps NUMBER`](#programs-and-threads). It also looks after a crash, and passes over what
  is damaged.

```
sd: error 3 min ago: not answering (40 since the computer started)
memory: 812 KB free, normally at least 1024
thread mixer: 95% of its stack used, 3891 of 4096 bytes
program 12, thread 2: waiting 40 s for the lock of /shared/list, held by process 15, thread 1
```

## Screen

Kshell shows its text over the picture, which comes back when it closes. It keeps the screen's
resolution. If none is set, it sets 960x540 if the monitor accepts it, and otherwise 800x600.
At 960x540 it has 135 columns and 36 rows, and at 800x600 112 columns and 40 rows, with an empty
border around them. The cursor is a green block that blinks. If the screen can't show the text,
kshell is only in the terminal, and the log says why.

The size is the smaller of the screen's and the terminal's, in columns and in rows, so in a
terminal of 80x24 long output has pages of 24 rows on the screen too.

If the screen's driver restarts, the screen starts empty, and the title, the last output and
the line being typed are shown again, in both places.

## Keyboard

- All connected keyboards work, as if they were one, on the Nano [those on its USB port](usb.md) and the [Bluetooth ones](bluetooth.md). A mouse does
  nothing.
- The layout is the one chosen for the programs, US at first. `set input.layout br` changes it for both, from the next
  key on, and it is kept ([the layouts](settings.md#the-keyboard-and-the-mouse)).
- Accents work as in the programs: in US International, `'` and then `a` give `á`, and `'` and then a space give `'`.
- Ctrl goes by the letter that the layout has on the key.
- Num Lock is on when kshell opens, and its light too. With it off, or with Shift held, the numeric pad moves the
  cursor, as Home, Up and the others.
- A key held for half a second repeats, 30 times a second.
- Alt and the Windows key, with a character, give nothing. In layouts with third characters, the right Alt gives those.

## Typing

| Key | What it does |
|---|---|
| Left, Right, Home, End | move in the line |
| Backspace, Delete | erase a character |
| Ctrl-U | erases the line |
| Ctrl-L | empties the screen and the terminal; the line being typed stays, at the top |
| Up, Down | the last 16 lines, also from before kshell was closed |
| Tab | completes the word: a command, a driver or module, a value, an action, a path, a key of a database |
| Tab again | shows what the word may be |

A line has at most 255 bytes; what is typed after that is ignored.

A folder that Tab completes ends in `/`, so that another Tab goes on inside it. A name with spaces gets
the quotes: `ls /sd/mu`, Tab, `tw`, Tab gives `ls "/sd/music/two words/`. The last quote comes with
the end of the word; after a folder, type it. Tab doesn't offer names with control characters.

## Long output

Output longer than the screen opens in a mode of its own, to move in it:

| Key | What it does |
|---|---|
| Up, Down | a row |
| Page Up, Page Down | a page |
| Home, End | the beginning, the end |
| `/`, a text, Enter | searches for it, from the top of the page on |
| `n` | the next one |
| `q` or Esc | leaves |

Upper and lower case are different in a search. After the end it goes on from the beginning,
and says so.

The output of a command has at most 128 KB; what doesn't fit is dropped, and the last line
says so.

Those 128 KB, the 16 lines that Up and Down remember, and the 1 MB of `check` are of the PC and the
Nano: each platform has [its own](../internals/platform.md#platform_limitsh).

## Oddities

- Ctrl-A in a terminal starts a [command from a script](../internals/kernel-kshell.md#commands-from-a-script):
  what is typed next doesn't show, until Enter or a second without keys. In the editor that text is lost.
- Characters that take two columns, such as Chinese ones and emoji, show as `?`.
- A character that the screen's font doesn't have also shows as `?` there, but not in the
  terminal.
- A terminal that doesn't tell its size, or has less than 20 columns or 4 rows, doesn't
  count for the size. With no screen either, it is taken as 80 columns by 24 rows. The size
  is only asked when kshell opens.
