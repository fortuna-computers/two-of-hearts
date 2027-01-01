# b2h-settings.h

A program's settings: what its user chose, kept through restarts (`library/base2h/settings.h`). A program reads one with
its default, and saves one, in one call. Where they are kept, and how the defaults of the computer count:
[Settings](../user/settings.md).

```c fragment
#include "base2h/base2h.h"
```

It is in `base2h.1`, in `/rom/lib`. A program that uses it also names `res2h.1`, which it needs:
[how a program is linked](README.md#building-it).

- [Names](#names)
- [Functions](#functions)
- [Example](#example)

## Names

- `program` is the name that the program chose for its settings: `"editor"` is `/settings/editor`. The name of the
  program's file doesn't matter, and a program may read the settings of another. The kernel says which names it takes
  ([settings](../internals/settings.md#names)). One that is NULL, empty, has a `/`, or is `.` or `..` has no values:
  reading gives the default, and changing `ERROR_FILE_BAD_NAME`.
- `name` is the key of one value, such as `tab`, or `colors/text` for `text` under `[colors]`.

A default is in the program's code, so a setting that was never saved isn't listed in `/settings/editor`.

## Functions

- [b2h_settings_get_int, _bool, _decimal](#b2h_settings_get_int-_bool-_decimal),
  [b2h_settings_get_text](#b2h_settings_get_text)
- [b2h_settings_set_int](#b2h_settings_set_int-_bool-_decimal-_text), [b2h_settings_reset](#b2h_settings_reset),
  [b2h_settings_open](#b2h_settings_open)

Each call opens the database, and closes it. On the board, with the card in memory, reading a value takes about 4 ms,
and saving one about 11 ms.

## b2h_settings_get_int, _bool, _decimal

### Synopsis

```c fragment
int64_t b2h_settings_get_int(const char *program, const char *name, int64_t otherwise);
bool b2h_settings_get_bool(const char *program, const char *name, bool otherwise);
double b2h_settings_get_decimal(const char *program, const char *name, double otherwise);
```

### Return value

The value, or `otherwise`. These never fail, so a program needs no check: `otherwise` also comes without a card, or
with a mistake in its file. A value of another type, or a database that can't be opened, such as for a name that the
kernel doesn't take, also gives a line in the log:

```
settings: /settings/editor tab: of another type
```

A whole number is also good as a decimal. A program that must know why there is no value opens the settings with
[b2h_settings_open](#b2h_settings_open).

## b2h_settings_get_text

### Synopsis

```c fragment
void b2h_settings_get_text(const char *program, const char *name, const char *otherwise, char *to, size_t size);
```

### Description

Puts the text in `to`, which has `size` bytes, with its zero. If there is none, or it doesn't fit, puts `otherwise`
there, and a text that doesn't fit has a line in the log. An `otherwise` that doesn't fit either is cut before the
character that has no room, never in the middle of one, also with a line in the log. With `size` 0 nothing is written.
`otherwise` may be the same memory as `to`.

## b2h_settings_set_int, _bool, _decimal, _text

### Synopsis

```c fragment
Error b2h_settings_set_int(const char *program, const char *name, int64_t value);
Error b2h_settings_set_bool(const char *program, const char *name, bool value);
Error b2h_settings_set_decimal(const char *program, const char *name, double value);
Error b2h_settings_set_text(const char *program, const char *name, const char *value);
```

### Description

Sets the value and saves it at once. The objects that `name` is in, such as `colors`, are created if they are missing.
A program that changes a value often, such as while a key is held, should wait until it is still before saving.

### Return value

`OK` once it is saved. `ERROR_SETTINGS_NO_CARD` without a card, `ERROR_BAD_TEXT` if the card's file has a mistake, and
the others of [a save](../internals/settings.md#errors). `ERROR_FILE_BAD_NAME` for the name of the program.

## b2h_settings_reset

### Synopsis

```c fragment
Error b2h_settings_reset(const char *program, const char *name);
```

### Description

Removes what the user chose, so that the default counts again. With an object, such as `colors`, all that is in it.

### Return value

`OK`, also if there was nothing to remove. Otherwise as for [setting](#b2h_settings_set_int-_bool-_decimal-_text).

## b2h_settings_open

### Synopsis

```c fragment
Error b2h_settings_open(const char *program, Database **settings);
```

### Description

Opens the settings as a database, to be written, for several changes at once. They are changed with
[`res2h`](res2h.md), and `res2h_db_close` saves them together, or says why it couldn't. Unlike the calls above, it
doesn't create the objects that a key is in.

### Return value

`OK`, and `*settings`, which is NULL after an error.

## Example

```c fragment
int tab = (int)b2h_settings_get_int("editor", "tab", 8);

Database *settings;
if (b2h_settings_open("editor", &settings) == OK) {
    res2h_db_set_int(settings, "width", 80);
    res2h_db_set_int(settings, "height", 25);
    Error e = res2h_db_close(settings); /* saves both */
}
```

`test/programs/try-settings.c` counts how many times it was run; with the argument `reset` it starts again.
