# Settings

What you choose for the computer and its programs is kept on the SD card, in the folder `settings`. There is one file
for the system, `/sd/settings/system`, and one for each program, such as `/sd/settings/editor`. They hold only what you
changed: the rest are defaults, which come with the computer, in `/rom/settings`.

`/settings` shows the two together, and that is where to look and to change. Of the system there are the
[time zone](#the-time-zone), the [volume](#the-volume), those of the [keyboard and the mouse](#the-keyboard-and-the-mouse),
the computer's [name and address](#the-network), and those of [Bluetooth](#bluetooth) so far. Another says
[what opens at the start](#what-opens-at-the-start).

## Looking and changing

In [kshell](kshell.md):

```
kshell> cat /settings/editor
tab = 8
wrap = true
kshell> set /settings/editor tab 4
tab is 4
```

In [the shell](shell.md#databases) it is the same with `dbget` and `dbset`:

```
/sd ♥> dbset /settings/editor tab 4
tab is 4
```

`edit /settings/editor` in kshell opens all of them as text. Only what you change there is saved.

Without a card, everything has its default, and saving says `no card to save the settings on`.

A program reads and saves its settings by itself, such as with [`b2h_settings_get_int`](../developer/b2h-settings.md).

## The time zone

The computer uses UTC until you say how far your time is from it. In Brazil:

```
kshell> set /settings/system system/time_zone "-03:00"
system/time_zone is "-03:00"
```

It goes from `-12:00` to `+14:00`, always with the sign and two digits on each side, and counts at once: in `date`, in
`ls`, and in the dates that a PC sees on the card. Ported programs use it too, from the next time that they start.
There is no summer time: change it by hand. If it is written in another way, the computer uses UTC, and the log says so.

## The volume

The volume goes from 0 to 100, and is 70 until you change it:

```
kshell> set /dev/audio/settings volume 40
volume is 40
kshell> set /dev/audio/settings mute true
mute is true
```

It counts at once, and the computer remembers it. `mute` is silence until you set it to `false`, turn a knob of the
speaker, or restart the computer.

In `/settings/system` it is `audio/volume`. A change made there counts only when the computer starts again.

## The keyboard and the mouse

The computer can't tell which keyboard you have, and takes it for a US one until you say which it is. For a Brazilian one:

```
kshell> set /dev/keyboard/settings layout br
layout is "br"
```

| Layout | Keyboard |
|---|---|
| `us` | US |
| `us-intl` | US International, with accents |
| `br` | Brazilian, ABNT2 |
| `gb` | UK |
| `de` | German |
| `fr` | French |
| `es` | Spanish |
| `it` | Italian |
| `pt` | Portuguese |

The others are changed in the same way:

| Setting | |
|---|---|
| `/dev/keyboard/settings repeat_delay` | how long you hold a key before it repeats, in milliseconds: 100 to 2000, 500 at first |
| `/dev/keyboard/settings repeat_rate` | how many times it repeats in a second: up to 60, 30 at first. With 0 it doesn't |
| `/dev/mouse/settings speed` | how far the pointer goes, as a percentage: 10 to 1000, 100 at first |

All of them count at once, and the computer remembers them. `set input.layout br` does the same. In kshell itself keys
always repeat at the first values.

In `/settings/system` they are `layout`, `repeat_delay`, `repeat_rate` and `mouse_speed`, in `input`. A change made
there counts only when the computer starts again.

## The network

The computer tells its name to the router, `two-of-hearts` until you change it:

```
kshell> set /net/settings name kitchen
name is "kitchen"
```

It can have letters, digits and hyphens, at most 63. The router hears it the next time that the computer connects. With
many routers you can then type the name in another computer in place of the address.

To see the address:

```
kshell> cat /net/interfaces/ethernet
connected = true
automatic = true
address = "10.0.0.23"
gateway = "10.0.0.1"
name_server = "10.0.0.1"
prefix = 24
```

The router chooses it. To choose it yourself, for the cable:

```
kshell> edit /net/interfaces/ethernet
```

Change `automatic` to `false` and write the `address`, such as `"10.0.0.50"`, and the `prefix`, which is 24 in most homes.
`gateway` and `name_server` are usually both the address of the router; without them only the computers of your home can be
reached. Save, and it counts at once. With `automatic` set to `true` again, the router chooses.

The computer also sets its clock from the internet, whenever it connects and then once a day. To set it only by hand:

```
kshell> set /net/settings set_clock false
set_clock is false
```

`clock_server` is who is asked, `pool.ntp.org` until you change it. If the clock is wrong, `show net` says why, in
`clock_error`.

The computer remembers all of this. In `/settings/system` it is in `net`. A change made there counts only when the
computer starts again.

## Bluetooth

| Setting | |
|---|---|
| `/dev/bluetooth/settings on` | whether the radio is on: `true` at first. Off, no Bluetooth keyboard or mouse works |
| `/dev/bluetooth/settings pair_without_number` | `false` at first: a keyboard or mouse on which you can't type a number must be very close to be paired. With `true`, it can be anywhere |

```
kshell> set /dev/bluetooth/settings on false
on is false
```

They count at once, and the computer remembers them. In `/settings/system` they have the same names, in `bluetooth`,
and a change made there counts only when the computer starts again. [Bluetooth](bluetooth.md) says how to pair
a keyboard when the computer has none.

### Wi-Fi

| Setting | |
|---|---|
| `/net/wifi/settings on` | whether the Wi-Fi radio is on: `true` at first |
| `/net/wifi/settings country` | where you are, in two capital letters, such as `BR`: it decides the channels that Wi-Fi may use. Empty at first |

```
kshell> set /net/wifi/settings country BR
country is "BR"
```

Both count at once. A new country cuts the connection for some seconds. `set net.wifi_on no` turns the radio off too.

In `/settings/system` they are `wifi_on` and `wifi_country`, in `net`.

The computer remembers the networks that it joined, and joins them again by itself. They are in `/net/wifi/known`, and
kept with their passwords in `/settings/secrets` ([below](#passwords)). Without a card they are forgotten when the
computer restarts: `saved` is then `false`.

The router chooses the computer's address. To choose it yourself, which counts only in that network:

```
kshell> edit /net/wifi/known
```

Under the name of the network, write the `address`, such as `"10.0.0.50"`, and the `prefix`, which is 24 in most homes.
`gateway` and `name_server` are as [for the cable](#the-network). Save, and it counts at once. Delete these lines, and
the router chooses again.

## What opens at the start

The computer starts into [the shell](shell.md), in [a terminal](terminal.md). To open another program in its place:

```
/sd ♥> dbset /settings/init program "/rom/bin/terminal /sd/bin/game 'two words'"
program is "/rom/bin/terminal /sd/bin/game 'two words'"
```

- The path is full. Words are split at spaces, and quotes join them, as in the shell.
- A program that only reads and writes text needs the terminal before it, as above.
- It counts from the next time that the one that is open ends, such as at `exit`. It opens again whenever it ends.

To go back to the shell:

```
/sd ♥> dbremove /settings/init program
```

If you can't type that, because the other program has the screen, [kshell](kshell.md) always opens: there it is
`unset /settings/init program`. If the program isn't there, or ends 3 times within 5 seconds of opening, the computer
says why and opens the shell by itself.

## Passwords

`/settings/secrets` has the passwords that the computer keeps, those of the Wi-Fi networks in `wifi`. You look at it and change it as the others, but its file
on the card is encrypted, so whoever finds or copies the card can't read them. Who uses the computer can, and so can any
program.

```
kshell> set /settings/secrets password "very hidden"
password is "very hidden"
```

The key stays in this computer, not on the card. So:

- A card moved to another computer loses its secrets there: `/settings/secrets` is empty, and they must be typed again.
  Back in the first computer they are there, unless the other one saved its own.
- When a computer saves secrets over a file that it can't read, it first renames that file to `secrets.old`. In the
  computer where it came from, delete `secrets` and rename `secrets.old` to `secrets`, in `/sd/settings`, to have them
  back. Only the last one is kept.
- After `do nvram erase` they must be typed again too, and the old ones are lost.
- The file can't be edited on a PC.

## Going back to the defaults

- One setting: remove it, with `unset /settings/editor tab`. A default can't be removed, only changed.
- All those of a program: `rm /settings/editor`.
- Everything: remove the folder `settings` of the card, here or on a PC.

## Changing the files on a PC

They are text, in the format TOML, and can be edited or copied to another card. What you changed counts when the program
opens its settings again.

If there is a mistake in a file, only its defaults count, nothing can be saved there, and the log says which line is
wrong:

```
settings: ERROR: /sd/settings/editor: line 12 isn't valid
```

Correct that line with `edit /sd/settings/editor`, or on a PC. The file stays as you wrote it until then. If you don't
need it, `rm /settings/editor` removes it.
