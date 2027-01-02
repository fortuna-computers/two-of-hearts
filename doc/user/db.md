# db

Shows and changes databases from the command line, and watches them.

## Synopsis

```
db list PATH [KEY]
db get PATH [KEY]
db set PATH KEY VALUE [KEY VALUE]...
db remove PATH KEY...
db watch PATH [KEY]
```

## Description

A database is what has values under keys: a TOML or JSON file, a folder, [the settings](settings.md), or one that a module
has, such as `/dev/audio/settings`. How a [key](../internals/database.md#keys) is written: `window/width`, `players/0` for
the first item of a list, and `players/-` for a new one at its end. The path needs no `/`: `game.toml` is a file of the
current folder. It must be there: `db` creates no files.

```
$ db list game.toml
title = "Hearts"
window/width = 80
$ db get game.toml window/width
80
$ db set game.toml window/width 100 title "Two of Hearts"
$ db remove game.toml title
```

### list

A line for each value, with its whole key, in the order of the database:

- A text is between quotes, with `\n` for a new line, so a line is always one value.
- An empty object or list is `{}` or `[]`, and a null of a JSON file is `null`.
- With a KEY, only what is at it, or inside it.
- If the whole database is a single value, or empty, its line has no key.

### get

- A simple value is alone, and a text without quotes, for pipes and scripts.
- An object is shown as TOML, as a database of its own. Without a KEY, so is the whole database. Comments aren't shown, and
  a long text stays on one line.
- A list is TOML with its name, such as `numbers = [1, 2, 3]`, or as `[[players]]` if all its items are objects.

TOML has no null, and is never a list as a whole. What has either is an error: `db list` shows it.

### set

Sets one or more values. All are saved together, or, after an error, none. It shows nothing if all went well. A KEY given
twice has the last VALUE. Comments in a TOML file stay.

A value that is there keeps its type:

| It is | What it can be set to |
|---|---|
| true or false | `true`, `false`, `yes`, `no` |
| a whole number | another one, of 64 bits, also as `0x1f` |
| a decimal | any number |
| a text | anything |
| a list or an object | nothing: only the values inside it |

A new one, or one that is null, gets its type from how the VALUE looks: `true` or `false`, a whole number, a decimal, or
else a text. So a new text can't be `40`. What a new value is inside of must be there.

### remove

Removes values, with all that is inside them, one after the other: after `players/0`, the second item is the first. All
are removed, or none. In a folder it does nothing: that is for `rm`.

### watch

Shows what `db get` would, and at each change an empty line and all of it again, until Ctrl-C:

```
$ db watch /dev/audio/settings volume
70

75
```

- Changes that come together may show once, with the last values.
- It may also show the same again: if the value was set to what it was, or if something else of the file changed, such as
  its mark "read-only".
- While the KEY isn't there, it shows `volume: not there`, and goes on.
- If another file takes the name of this one, it goes on with the new one. If the file is removed, or the device goes
  away, that is an error, and it ends. Through a link, it notices neither for a file.
- Of a folder, it hears of what is directly in it.

## Result

| | |
|---|---|
| 0 | all went well |
| 1 | something failed, or isn't there. The reason goes to `error`, for a file with a mistake with its line |
| 2 | it was used wrongly, and shows how it is used |
