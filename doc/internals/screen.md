# Screen

The module `screen` has the monitor: `/dev/screen`. So far a program can write characters on it, in the
[text mode](drivers.md#the-text-mode) of the driver, and choose between the text and the picture. Drawing in the picture,
choosing its size and the windows come later. It is in `kernel/screen/`.

- [/dev/screen/text](#devscreentext)
- [/dev/screen/settings](#devscreensettings)
- [From a program](#from-a-program)
- [When the screen goes away](#when-the-screen-goes-away)
- [The part screen](#the-part-screen)
- [screen/first-mode.h](#screenfirst-modeh)
- [Inside](#inside)

## /dev/screen/text

A [block](block.md) with a grid of `text_rows` x `text_columns` cells (36 x 135 at 960x540), row after row. Each has 4
bytes, the `TextCell` of `kernel/devices/graphics.h`:

| Bytes | | |
|---|---|---|
| 0, 1 | `character` | Unicode, the low byte first. 0 shows as a space |
| 2 | `ink` | the color of the letter, 0 to 15: the [ANSI ones](drivers.md#the-text-mode) |
| 3 | `paper` | the color behind it, the same |

The cell of a column and row is number `row * text_columns + column`. At first all are spaces, ink 7 and paper 0.

- **Through a pointer**: [`block_map`](block.md#block_map) gives the grid, and nothing shows until a `block_flush`
  (`res_flush` in a program). That sends the driver only the cells that differ from what was last shown.
- **`block_write`** shows its cells at once, and nothing of what else was changed through a pointer. Position and size are
  multiples of 4.
- **Anyone** opens it, to read or to write, as many as want. All have the same grid, and a flush shows what all of them
  changed.
- **Closing** flushes nothing: what wasn't flushed stays in the grid, and the next flush of anyone shows it.
- **With the text mode off**, a flush is accepted and shows later, when the text mode is turned on. That clears nothing.
- The size can't be changed.

| Error | |
|---|---|
| `ERROR_BAD_REQUEST` | an ink or paper above 15: the screen stays as it was, and after a `block_write` the grid too. A position or size that isn't a multiple of 4, or past the end |
| `ERROR_BLOCK_MAPPED` | a write past the end, while somebody has it [mapped](block.md#mapping) |
| `ERROR_GONE` | from the open: no screen has come yet, or there was no memory for its grid. From the others: the screen has [another size](#when-the-screen-goes-away) now |
| `ERROR_NOT_SUPPORTED` | `block_resize` |
| others | a fault of the driver. The cells were accepted, and the next flush sends all of them again |

## /dev/screen/settings

A [database](database.md), the same for all who open it:

| Key | Type | At the start | |
|---|---|---|---|
| `text_mode` | bool | false | the text shows, and not the picture |
| `text_columns`, `text_rows` | int | 0 until a screen comes | the size of `text`. Only to read |
| `text_cursor_column`, `text_cursor_row` | int | 0 | a place outside the grid becomes the nearest one in it |
| `text_cursor_visible` | bool | false | the cursor is a green block that blinks |

- All the changes of a flush are made together, or none.
- The cursor moves at the flush of the settings, whatever `text` has.
- Nothing is kept through restarts of the computer.
- What is set before a screen comes, or while [kshell](../user/kshell.md) is open, counts when the module has the screen.
- The text stays when the program that wrote it ends, even in a crash. So does `text_mode`.
- [Subscribers](database.md#hearing-of-changes) hear also of another size, and of `text_mode` changed in
  [the part](#the-part-screen).

| Error | |
|---|---|
| `ERROR_NOT_FOUND` | there is no such key |
| `ERROR_BAD_REQUEST` | a value of another type |
| `ERROR_NOT_SUPPORTED` | `text_columns` and `text_rows` can't be changed, and no key removed or moved |
| others | a fault of the driver. The settings have changed all the same |

## From a program

A line in white on dark blue, with the cursor after it:

```c fragment
typedef struct {
    uint16_t character;
    uint8_t ink, paper;
} Cell;

static const char hello[] = "Hello";
Database *settings;
Block *text;
void *memory;

db_open("/dev/screen/settings", OPEN_WRITE, &settings, NULL, 0);
block_open("/dev/screen/text", OPEN_WRITE, &text);
if (block_map(text, &memory) == OK) {
    Cell *cells = memory;

    for (int i = 0; i < 5; i++)
        cells[i] = (Cell){ .character = hello[i], .ink = 15, .paper = 4 };
    res_flush((Handle *)text, NULL);
    db_set_int(settings, "text_cursor_column", 5);
    db_set_bool(settings, "text_cursor_visible", true);
    db_set_bool(settings, "text_mode", true);
}
block_close(text);
db_close(settings); /* flushes */
```

`test/programs/write-text.c` does this, with the errors looked at.

## When the screen goes away

- **Kshell opens**, and takes the screen. Flushes and settings are accepted meanwhile. When it closes, the module shows
  again the text, or the picture.
- **The driver restarts**: the same.
- **The screen comes back with another size**: a new, empty grid. Who has `text` open gets `ERROR_GONE` from a flush, a read or
  a write, but the pointer stays good until the close. Open `text` again to get the new one. To hear of it, subscribe to
  `text_columns` and `text_rows`.
- **Something else ends the text mode**, such as the action `test_picture` of the Nano's driver: a line in the log. What
  is flushed is accepted, and shows when `text_mode` is set to true again, also if it was true already, or when the
  screen comes back.

Only the first screen that comes is used. If it has no mode, the module sets [the first one](#screenfirst-modeh), so that
the monitor has a signal from the start of the computer.

## The part screen

| Value | |
|---|---|
| `text_mode` | as in [the settings](#devscreensettings); can be changed, such as with `set screen.text_mode no` in kshell |
| `columns`, `rows` | the size of the text |
| `flushes` | how many of `text` were accepted |
| `cells_sent` | how many cells went to the driver |

## screen/first-mode.h

For the module and for kshell, which may find a screen without a mode too.

### screen_set_first_mode

```c fragment
Error screen_set_first_mode(Device *d);
```

Sets 960x540 if the monitor accepts it (`MONITOR_ACCEPTS`), and otherwise 800x600, also if setting 960x540 fails. The
picture is black. It takes long, so never in `added_event`. Between `device_begin` and `device_end`.

### screen_accepts_wide

```c fragment
bool screen_accepts_wide(const GraphicsMode *modes, unsigned count);
```

Whether it would choose 960x540 on a screen with these modes.

## Inside

- **The thread `screen`** sleeps until a screen comes: after the start, a restart of the driver, or kshell. It opens the
  text mode, since only that tells the size, sets a mode if there was none, and then shows the text or ends the text mode.
  So an empty text may show for a frame. `added_event` only wakes it.
- **Two copies of the grid**: `cells`, which programs map, and `shown`, the last that was accepted. A flush copies `cells`
  once to a third place, checks that copy, since a program may be writing meanwhile, and sends what differs from `shown`.
  At 960x540 the three take 58 KB, from the first screen on, and on the Nano up to 13 more, as
  [mapped memory](block.md#mapping) is rounded up.
- **One lock**, `screen_lock`, covers all, and is held during the calls to the driver, so that the screen can't go away in
  the middle.
- **A grid of another size** takes the place of the old one, which stays in memory until its last user closes it.
