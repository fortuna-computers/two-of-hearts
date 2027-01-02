# Screen

The module `screen` has the monitor: `/dev/screen`. A program can draw in its picture, change its colors and its size,
or write characters, in the [text mode](drivers.md#the-text-mode) of the driver, and choose which of the two shows.
With [two pictures](#two-pictures) it draws in one while the other shows. Anyone can take a
[screenshot](#devscreenscreenshot). The windows come later. It is in `kernel/screen/`.

- [/dev/screen/text](#devscreentext)
- [/dev/screen/pixels0](#devscreenpixels0)
- [/dev/screen/pixels1](#devscreenpixels1)
- [/dev/screen/palette](#devscreenpalette)
- [/dev/screen/frames](#devscreenframes)
- [/dev/screen/screenshot](#devscreenscreenshot)
- [/dev/screen/settings](#devscreensettings)
- [From a program](#from-a-program)
- [Two pictures](#two-pictures)
- [Changing the size](#changing-the-size)
- [When the screen goes away](#when-the-screen-goes-away)
- [The part screen](#the-part-screen)
- [screen/first-mode.h](#screenfirst-modeh)
- [Inside](#inside)

## /dev/screen/text

A [block](block.md) with a grid of `text_rows` x `text_columns` cells (36 x 135 at 960x540), row after row. Each has 4
bytes, the `TextCell` of `kernel/program-types.h`, which programs include too:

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

## /dev/screen/pixels0

A [block](block.md) with the picture: `width` x `height` bytes, from left to right and from top to bottom. Each is the
number of a color of the [palette](#devscreenpalette). The pixel (x, y) is the byte `y * width + x`.

- **It is the memory from which the video is made**, so what is written shows at the next frame, through a pointer
  ([`block_map`](block.md#block_map)) or with `block_write`.
- **A flush** (`block_flush`, or `res_flush` in a program) does nothing with one picture. With two it
  [shows this one](#two-pictures).
- **Anyone** opens it, to read or to write, as many as want. Two that draw spoil each other's picture.
- **With the text mode on** it isn't seen, but it is there, and can be drawn on.
- What was drawn stays when the program ends.
- In a mode whose picture the processor can't reach, as with [`--no-framebuffer`](emulator.md) in the emulator, there is
  no `pixels0`.

| Error | |
|---|---|
| `ERROR_FILE_NOT_FOUND` | from the open: there is none in this mode |
| `ERROR_GONE` | from the open: no screen has come yet. From the others: the picture was [replaced](#when-the-screen-goes-away) |
| `ERROR_BAD_REQUEST` | a write past the end; `ERROR_BLOCK_MAPPED` while somebody has it [mapped](block.md#mapping) |
| `ERROR_NOT_SUPPORTED` | `block_resize`: the size changes in [the settings](#changing-the-size) |

## /dev/screen/pixels1

The second picture, the same in all as [`pixels0`](#devscreenpixels0). It is there only while `pictures` is 2 in
[the settings](#devscreensettings); otherwise the open is `ERROR_FILE_NOT_FOUND`. See [Two pictures](#two-pictures).

## /dev/screen/palette

A [block](block.md) with the 256 colors, as the hardware has them. On the Nano and in the emulator: 2 bytes each, the low
one first, `0x0RGB`, with 4 bits for each of red, green and blue. So orange is `0xf80`.

A change shows at the next frame, also where that color is drawn already. It is open to all, as `pixels0`, with the same
errors. It is always the same block: it stays through changes of size and restarts of the driver. If the driver can't give
its palette, it isn't there.

At the start it has the system colors:

| Numbers | |
|---|---|
| 0 to 215 | `red * 36 + green * 6 + blue`, each from 0 to 5, for the levels 0, 3, 6, 9, C and F of the hardware |
| 216 to 225 | the other grays: 1, 2, 4, 5, 7, 8, A, B, D and E |
| 226 to 255 | black, for programs to change |

Nobody puts them back when a program that changed them ends.

## /dev/screen/frames

A [stream](stream.md) that says when a new frame starts, 60 times per second. Only to read, by as many as want.

- **A read** sleeps until a frame starts, and gives one byte, always 1. If more than one started since the last read of
  this reader, it is still one byte, at once.
- **After a flush that changes the picture**, the frames from before it no longer count, for any reader. So the first
  read after it means: that picture is on the monitor, and the other one is free.
- With one picture it gives the pace of an animation.
- **Nothing comes** while [kshell](../user/kshell.md) has the screen, or without a screen. A program that can't wait
  gives a limit, or waits for its `signals` too, with `res_wait`.
- To open it to write is `ERROR_FILE_READ_ONLY`.

## /dev/screen/screenshot

A [block](block.md) with a copy of the picture that shows: `width` x `height` bytes, as in
[`pixels0`](#devscreenpixels0), and then the [palette](#devscreenpalette), 512 bytes. Only to read.

- **Each open has its own**, which stays the same until it is closed.
- **The copy is made by the first read or `block_map`**, not by the open. It takes about 0.1 s. Until it ends the
  pictures don't swap: a flush is accepted, but it shows afterwards, and [`frames`](#devscreenframes) is silent until
  then. So a program that [waits for its frames](#two-pictures) is never caught half way.
- With one picture, or if a program draws in the one that shows, the copy may have half of a drawing.
- With the text mode on, or while kshell is open, it has the picture underneath.
- In 320x240 it is the picture of 320x240, not what the monitor shows at 2x.
- From the PC, [`pc-link.py screenshot`](../user/pc-link.md#screenshots) saves what shows as a PNG, also the text.

| Error | |
|---|---|
| `ERROR_FILE_NOT_FOUND` | from the open: this mode has no `pixels0` |
| `ERROR_FILE_READ_ONLY` | from the open: to write |
| `ERROR_NO_MEMORY` | from the open: it would leave less than [`MEMORY_KEPT_FREE`](platform.md#platform_limitsh) |
| `ERROR_GONE` | from the open: no screen has come yet. From a read or `block_map`: the picture was [replaced](#when-the-screen-goes-away) before the copy was ready. Open it again |

## /dev/screen/settings

A [database](database.md), the same for all who open it:

| Key | Type | At the start | |
|---|---|---|---|
| `width`, `height` | int | 0 until a screen comes | the size of the picture. [Can be changed](#changing-the-size) |
| `pictures` | int | 1 | 1 or 2: with 2 there is [`pixels1`](#two-pictures). Changes [as the size](#changing-the-size) |
| `colors` | int | 256 | only to read |
| `modes` | list of objects | empty until a screen comes | the sizes that there are. Only to read |
| `text_mode` | bool | false | the text shows, and not the picture |
| `text_columns`, `text_rows` | int | 0 until a screen comes | the size of `text`. Only to read |
| `text_cursor_column`, `text_cursor_row` | int | 0 | a place outside the grid becomes the nearest one in it |
| `text_cursor_visible` | bool | false | the cursor is a green block that blinks |

Each of `modes` has `width`, `height` and `monitor`, which is what the monitor says of it: `"accepts"`, `"refuses"`, or
`"unknown"` if it didn't say.

- All the changes of a flush are made together, or none.
- The cursor moves at the flush of the settings, whatever `text` has.
- Nothing is kept through restarts of the computer.
- What is set before a screen comes, or while [kshell](../user/kshell.md) is open, counts when the module has the screen.
- The text stays when the program that wrote it ends, even in a crash. So does `text_mode`.
- [Subscribers](database.md#hearing-of-changes) hear also of another size, of a [lost picture](#when-the-screen-goes-away), and
  of `text_mode` changed in [the part](#the-part-screen).

| Error | |
|---|---|
| `ERROR_NOT_FOUND` | there is no such key |
| `ERROR_BAD_REQUEST` | a value of another type, a size that isn't in `modes`, or `pictures` other than 1 or 2 |
| `ERROR_NOT_SUPPORTED` | a size that the monitor refuses, or 2 pictures in one that can't have them. Changing `colors`, `modes`, `text_columns` or `text_rows`, and removing or moving a key |
| `ERROR_IN_USE` | another size or number of pictures, while [kshell](../user/kshell.md) has the screen |
| `ERROR_GONE` | the same, and there is no screen, or its driver is restarting |
| others | a fault of the driver. If it was in changing the size, nothing has changed; otherwise the settings have, all the same |

## From a program

A line in white on dark blue, with the cursor after it:

```c fragment
static const char hello[] = "Hello";
Database *settings;
Block *text;
void *memory;

db_open("/dev/screen/settings", OPEN_WRITE, &settings, NULL, 0);
block_open("/dev/screen/text", OPEN_WRITE, &text);
if (block_map(text, &memory) == OK) {
    TextCell *cells = memory;

    for (int i = 0; i < 5; i++)
        cells[i] = (TextCell){ .character = hello[i], .ink = 15, .paper = 4 };
    res_flush((Handle *)text, NULL);
    db_set_int(settings, "text_cursor_column", 5);
    db_set_bool(settings, "text_cursor_visible", true);
    db_set_bool(settings, "text_mode", true);
}
block_close(text);
db_close(settings); /* flushes */
```

`test/programs/write-text.c` does this, with the errors looked at. [`terminal`](../user/terminal.md) shows the text of other
programs here.

A square in orange, in the middle of the picture:

```c fragment
Block *picture, *palette;
void *pixels, *colors;
int64_t width, height;

db_get_int(settings, "width", &width);
db_get_int(settings, "height", &height);
if (block_open("/dev/screen/pixels0", OPEN_WRITE, &picture) == OK && block_map(picture, &pixels) == OK &&
    block_open("/dev/screen/palette", OPEN_WRITE, &palette) == OK && block_map(palette, &colors) == OK) {
    ((uint16_t *)colors)[240] = 0xf80;
    for (int y = height / 2 - 50; y < height / 2 + 50; y++)
        memset((uint8_t *)pixels + y * width + width / 2 - 50, 240, 100);
}
```

`test/programs/draw-picture.c` is a whole one.

## Two pictures

With one picture the monitor shows each drawing while it is made. With two, a program draws in the one that doesn't
show, and then shows it whole:

```c fragment
db_set_int(settings, "pictures", 2);
db_flush(settings); /* and then open and map pixels0 and pixels1 */
stream_open("/dev/screen/frames", OPEN_READ, &frames, 0);

for (;;) {
    draw(pixels1);
    res_flush((Handle *)block1, NULL);
    stream_read(frames, &byte, 1, NULL, FOREVER); /* now pixels0 is free */
    draw(pixels0);
    res_flush((Handle *)block0, NULL);
    stream_read(frames, &byte, 1, NULL, FOREVER); /* now pixels1 is free */
}
```

`test/programs/swap-pictures.c` does this, with the errors looked at, and ends with "stop".

- **Why it waits**: the video goes on reading the old picture until the next frame starts. Who draws there before is
  seen drawing.
- **A flush** of `pixels0` or `pixels1` shows that one, from the next frame on. If it shows already, nothing happens. Of
  two flushes before a frame, the last one counts.
- **At the start**, and after each [change of size](#changing-the-size) or [lost picture](#when-the-screen-goes-away),
  `pixels0` shows.
- The hidden picture has what was drawn two steps ago, not the last one.
- Nothing tells which one shows. Who swaps knows.
- **While kshell has the screen**, or during a [screenshot](#devscreenscreenshot), a flush is accepted and shows
  afterwards.
- `pictures` stays 2 when the program ends. The second picture takes 518 KB, from the first time on.
- If the driver fails to show it, the flush gives its error, and the old picture goes on.

## Changing the size

`width` and `height` in the same flush are one change:

```c fragment
db_set_int(settings, "width", 800);
db_set_int(settings, "height", 600);
Error e = db_flush(settings);
```

With only one of them the other stays, and the two together must be in `modes`. The size that there is already is `OK`, and
nothing happens.

- **`pictures`** changes in the same way, alone or in the same flush. With a change of size alone the number stays, or
  is 1 if the new size can't have two.
- **320x240**, for games, is in `modes` where the driver has it: in the emulator, not yet on the Nano. The monitor shows
  it at 2x, with black around it where it doesn't fill the screen ([how](emulator.md#the-game-mode)). The picture is of
  320x240 for the program, and the [text](#devscreentext) has the size of what the monitor gets, such as 135 x 36
  characters.
- All the pictures of the new size are black, and the palette keeps its colors. The [text](#devscreentext) is a new one,
  empty, and shows if `text_mode` is on.
- **Who had `pixels0` or `pixels1` open** gets `ERROR_GONE` from all its calls, and opens it again. The pointer stays
  good until the close, but what is drawn there with the old size spoils the new picture. To hear of a change, subscribe
  to `width`, `height` and `pictures`.
- **The size chosen lasts until the computer restarts**, with the number of pictures, also through a restart of the
  driver. At the next start it is again [the first one](#screenfirst-modeh).
- Kshell can't change it, since it has the screen: `set` says that it is in use. From the PC, a script can, with
  [`open_database`](pc-tool.md).

## When the screen goes away

- **Kshell opens**, and takes the screen. Flushes and settings are accepted meanwhile, but for the size, and the picture
  can be drawn on. When it closes, the module shows again the text, or the picture.
- **The driver restarts**: the same, with the size that there was, but the picture is lost.
- **The picture is lost**, or the screen comes back with another size: as after a [change of size](#changing-the-size),
  `pixels0` and `pixels1` give `ERROR_GONE`, and each has to be opened again and drawn. Who subscribed to any key of the
  settings hears of it, also if the size is the same. A picture that was lost isn't always black.
- **The screen comes back with another size**: a new, empty grid. Who has `text` open gets `ERROR_GONE` from a flush, a read or
  a write, but the pointer stays good until the close. Open `text` again to get the new one. To hear of it, subscribe to
  `text_columns` and `text_rows`.
- **Something else sets the mode with one picture**, such as `test_picture` too: the next flush that swaps gives
  `ERROR_GONE`, and `pictures` is 1. A line in the log.
- **Something else ends the text mode**, such as the action `test_picture` of the Nano's driver: a line in the log. What
  is flushed is accepted, and shows when `text_mode` is set to true again, also if it was true already, or when the
  screen comes back.

Only the first screen that comes is used. If it has no mode, the module sets [the first one](#screenfirst-modeh), so that
the monitor has a signal from the start of the computer.

## The part screen

| Value | |
|---|---|
| `width`, `height` | the size of the picture; only to read |
| `pictures` | 1 or 2; only to read |
| `mode_changes` | how many times the settings changed the size or `pictures` |
| `swaps` | how many times the other picture was shown |
| `screenshots` | how many were taken |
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

Sets the size that was [chosen](#changing-the-size) since the start, with its number of pictures, if the monitor doesn't
refuse it. Without one, or if that fails, with one picture: 960x540 if the monitor accepts it (`MONITOR_ACCEPTS`), and
otherwise 800x600, also if setting 960x540 fails. All is black. It takes long, so never in `added_event`. Between
`device_begin` and `device_end`.

### screen_accepts_wide

```c fragment
bool screen_accepts_wide(const GraphicsMode *modes, unsigned count);
```

Whether it would choose 960x540 on a screen with these modes, if nobody chose a size.

### screen_keep_mode

```c fragment
void screen_keep_mode(uint16_t width, uint16_t height, unsigned pictures);
```

From now on this is the size chosen, with 1 picture or 2. Takes no lock.

## Inside

- **The thread `screen`** sleeps until a screen comes: after the start, a restart of the driver, or kshell. It opens the
  text mode, since only that tells the size, sets a mode if there was none, and then shows the text or ends the text mode.
  So an empty text may show for a frame. `added_event` only wakes it.
- **Two copies of the grid**: `cells`, which programs map, and `shown`, the last that was accepted. A flush copies `cells`
  once to a third place, checks that copy, since a program may be writing meanwhile, and sends what differs from `shown`.
  At 960x540 the three take 58 KB, from the first screen on, and on the Nano up to 13 more, as
  [mapped memory](block.md#mapping) is rounded up.
- **One lock**, `screen_lock`, covers all, and is held during the calls to the driver, so that the screen can't go away in
  the middle. Also during a change of size, in the thread that flushes: the other calls wait, on the Nano about 40 ms. Only
  reading and writing `pixels0` and `palette` copies without it.
- **Each picture is a small object**, which the next one replaces, and whose last user frees it. The memory is the driver's
  and is never freed ([`graphics_set_mode`](drivers.md#graphics_set_mode)), so the address is the same with every size.
- **Whether the picture is still there** when the screen comes back, `graphics_current_mode` tells, with the number of
  restarts of the driver: it may have restarted while kshell had the screen. Then `graphics_close_text` can still say that
  it was lost.
- **The monitor is asked** for `modes` when the screen comes, at a change of size and when the list is listed, but not for
  each key: on the Nano it is read over I2C.
- **A grid of another size** takes the place of the old one, which stays in memory until its last user closes it.
- **Which picture shows**: `wanted` is the one that was last flushed, `shown` what the driver was last told. They differ
  only while the driver can't be told, and then no reader of `frames` gets anything.
- **`frames`** is a count, since the driver's event may come in an interrupt, where nobody can be woken through the
  resolver. The event counts, and wakes the thread `screen`, if somebody has `frames` open; that thread calls
  `resolver_ready`. After a swap the readers ignore all up to the count of that moment.
- **A frame that is too early**: the driver decides to send the event under its lock, and sends it without. A swap in
  just that moment takes the event for its own, and one frame may show a drawing half made. Not seen in the tests.
- **A screenshot holds the swaps** with a count, as several may be taken at once. It copies 8 KB and rests for 1 ms,
  again and again, without the lock: a long copy at full speed would shift the Nano's picture. Not in the open, because
  the resolver opens and closes only one thing of `/dev/screen` at a time, and all the others would wait.
