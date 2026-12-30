# Settings

What you choose for the computer and its programs is kept on the SD card, in the folder `settings`. There is one file
for the system, `/sd/settings/system`, and one for each program, such as `/sd/settings/editor`. They hold only what you
changed: the rest are defaults, which come with the computer, in `/rom/settings`.

`/settings` shows the two together, and that is where to look and to change. Of the system there are the
[time zone](#the-time-zone) and the [volume](#the-volume) so far.

## Looking and changing

In [kshell](kshell.md):

```
kshell> cat /settings/editor
tab = 8
wrap = true
kshell> set /settings/editor tab 4
tab is 4
```

`edit /settings/editor` opens all of them as text. Only what you change there is saved.

Without a card, everything has its default, and saving says `no card to save the settings on`.

## The time zone

The computer uses UTC until you say how far your time is from it. In Brazil:

```
kshell> set /settings/system system/time_zone "-03:00"
system/time_zone is "-03:00"
```

It goes from `-12:00` to `+14:00`, always with the sign and two digits on each side, and counts at once: in `date`, in
`ls`, and in the dates that a PC sees on the card. There is no summer time: change it by hand. If it is written in
another way, the computer uses UTC, and the log says so.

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

## Passwords

`/settings/secrets` has the passwords that the computer keeps. You look at it and change it as the others, but its file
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
