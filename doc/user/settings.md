# Settings

What you choose for the computer and its programs is kept on the SD card, in the folder `settings`. There is one file
for the system, `/sd/settings/system`, and one for each program, such as `/sd/settings/editor`. They hold only what you
changed: the rest are defaults, which come with the computer, in `/rom/settings`.

`/settings` shows the two together, and that is where to look and to change. The settings of the system don't do
anything yet: the parts of the computer that will use them aren't ready.

## Looking and changing

In [kshell](kshell.md):

```
kshell> read /settings/editor
tab = 8
wrap = true
kshell> set /settings/editor tab 4
tab is 4
```

`edit /settings/editor` opens all of them as text. Only what you change there is saved.

Without a card, everything has its default, and saving says `no card to save the settings on`.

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
