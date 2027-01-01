# terminal.h

The core of a terminal (`library/terminal/terminal.h`): what a program writes, text with codes, becomes cells to show,
and keys and the mouse become the bytes that the program reads. It opens nothing and doesn't know where it is shown, so the same code
serves the text mode and a window.

```c fragment
#include "terminal/terminal.h"
```

- [Using it](#using-it)
- [What it understands](#what-it-understands)
- [Cells](#cells)
- [Keys](#keys)
- [The mouse](#the-mouse)
- [The history](#the-history)
- [Functions](#functions)
- [Example](#example)

## Using it

It isn't a library of `/rom/lib`: it is built into each program that uses it. In the `Makefile`, such a program needs
the three libraries that the core calls, and its name in `terminal-rules`:

```
LIBRARIES_terminal-core := core.1 base2h.1 res2h.1
```

[`/rom/bin/terminal`](../user/terminal.md), in `programs/terminal/`, is the one that shows it in the text mode.

Inside is [libvterm](https://github.com/fortuna-computers/two-of-hearts/tree/master/third_party/libvterm), the library
of Neovim's terminal.

- A terminal is used by one thread at a time. A program may have several terminals.
- On the Nano, one of 135 columns and 36 rows takes about 450 KB of the program's memory, and 960 KB with
  [the history](#the-history) full. Each second it goes through 147 KB of plain lines that scroll, 104 KB of colored
  ones, or 937 KB of text that doesn't scroll. Reading all of its cells takes 3 ms.

## What it understands

What xterm does, in text of UTF-8: colors and marks, moving the cursor, clearing, inserting and deleting, a region that
scrolls, the other screen, and the questions about the cursor and the terminal. So programs get `TERM=xterm-256color`.

- A code or a character may be split between two writes.
- Unknown codes, the bell, the title and the shape of the cursor show nothing.
- What isn't UTF-8 shows U+FFFD, and so do U+0080 to U+009F.
- An accent that comes as a character of its own, after its letter, is lost.

## Cells

```c fragment
enum { TERMINAL_BOLD = 1, TERMINAL_UNDERLINE = 2, TERMINAL_ITALIC = 4,
       TERMINAL_STRIKE = 8, TERMINAL_BLINK = 16 };

typedef struct {
    uint32_t character; /* Unicode; a space when empty */
    uint8_t ink, paper; /* 0 to 255, xterm's; 0 to 15: the ANSI ones */
    uint8_t marks;      /* TERMINAL_BOLD and the others */
} TerminalCell;
```

Who draws needs only to draw this: the rest is already in it.

- Without a color, ink 7 on paper 0.
- Bold with an ink of 0 to 7 has the bright one, 8 to 15, and keeps its mark.
- Reverse, of a character or of the whole screen, has the ink and the paper exchanged.
- A 24-bit color is the nearest of 16 to 255. The first 16 aren't used for it, since each terminal shows its own.
- A wide character takes two cells. The second one has a space, with the same colors.
- Hidden text is spaces.

## Keys

[`terminal_key`](#terminal_key) takes the events of [`b2h_keyboard_read`](b2h-keyboard.md#b2h_keyboard_read) as they come:

| Keys | What is sent |
|---|---|
| With a character | The character, in UTF-8 |
| Enter, Backspace, Tab, Escape | `\r`, 0x7F, `\t`, 0x1B |
| Arrows, Home, End | `ESC [ A` and so on, or `ESC O A` if the program asked |
| F1 to F12, Insert, Delete, Page Up, Page Down | xterm's codes |
| Ctrl and a letter | 1 to 26: Ctrl-C is 3, Ctrl-D is 4 |
| Alt and a key | `ESC`, and then the key, a letter as a small one |
| The number pad | Its character, or its code if the program asked; without one, the arrow or other key that it is |

- Nothing is sent for a release, for a key with Windows held, and for the keys that aren't in the table.
- Ctrl-I, Ctrl-J and Ctrl-M send `ESC [ 105 ; 5 u` and the like, so that a program can tell them from Tab and Enter. So do
  Ctrl with what isn't a letter, and Enter, Backspace and Escape with Shift or Ctrl.

## The mouse

[`terminal_mouse`](#terminal_mouse) sends something only if the program asked for it:

| The program writes | It gets |
|---|---|
| `ESC [?1000h` | The buttons and the wheel |
| `ESC [?1002h` | Also movement, from cell to cell, while a button is held |
| `ESC [?1003h` | All movement |
| `ESC [?1006h`, with one of the others | The form `ESC [ < 0 ; column ; row M`, with `m` for a release, in place of the old one, `ESC [ M` and three characters |

The same with `l` in place of `h` ends it. Only the buttons 1 to 3 have codes.

## The history

The last 1,000 lines that left the top of the screen are kept, and [`terminal_look_back`](#terminal_look_back) moves
through them. The cells are then those of this view, and the cursor isn't visible when it is below it.

- New text doesn't move the view, until its lines are the oldest and go.
- A key that sends something takes it to the newest lines, and so does another size.
- A program that uses the other screen, as an editor, gives no lines to the history, and can't be looked back from.
- `ESC [3J` empties it.
- When the screen gets more rows, the newest lines come back to it. With fewer, those that go enter the history, but
  they are lost if the other screen shows at that moment.
- A line keeps its width, and for each cell the character and the colors: no marks, and a `?` for what has more than 16
  bits.
- It takes 4 bytes per cell, up to the last one that shows something: about 540 KB when it is full of whole lines of 135
  columns. The memory is taken as lines come. Without it, the oldest lines go.

## Functions

- [terminal_create](#terminal_create), [terminal_close](#terminal_close), [terminal_resize](#terminal_resize)
- [terminal_write](#terminal_write), [terminal_key](#terminal_key), [terminal_mouse](#terminal_mouse)
- [terminal_look_back](#terminal_look_back)
- [terminal_cells](#terminal_cells), [terminal_cursor](#terminal_cursor), [terminal_changed](#terminal_changed)

### terminal_create

```c fragment
typedef void TerminalSend(void *data, const char *bytes, size_t size);

Error terminal_create(int columns, int rows, TerminalSend *send, void *data,
                      Terminal **terminal);
```

An empty terminal. `columns` and `rows` go from 1 to `TERMINAL_MAX`, 1000.

`send` gets what goes to the program, with `data`: the keys, the mouse, and the answers to its questions. It is called only
from inside `terminal_write`, `terminal_key` and `terminal_mouse`, maybe several times in one call, and can't call the terminal.

- `ERROR_BAD_REQUEST`: a wrong size.
- `ERROR_NO_MEMORY`.

After an error `*terminal` is NULL.

### terminal_close

```c fragment
void terminal_close(Terminal *terminal);
```

Gives the memory back. NULL does nothing.

### terminal_resize

```c fragment
Error terminal_resize(Terminal *terminal, int columns, int rows);
```

Lines are cut, or get more room: they aren't wrapped again. With fewer rows, those at the top go, if the cursor is at the
bottom: they enter [the history](#the-history). The errors are those of `terminal_create`, and after one the terminal is as before.

### terminal_write

```c fragment
void terminal_write(Terminal *terminal, const char *text, size_t size);
```

What the program wrote, in pieces of any size.

### terminal_key

```c fragment
void terminal_key(Terminal *terminal, const B2hKeyEvent *event);
```

A key, which [becomes bytes](#keys) for `send`.

### terminal_mouse

```c fragment
typedef struct {
    int column, row; /* where the pointer is */
    int button;      /* as in B2hMouseEvent; 0: none */
    bool pressed;    /* the button: or else it was released */
    int wheel;       /* 1 up, -1 down */
    unsigned held;   /* B2H_SHIFT and the others */
} TerminalMouse;

bool terminal_mouse(Terminal *terminal, const TerminalMouse *event);
```

What the [mouse](b2h-mouse.md) did, as [bytes](#the-mouse) for `send`. `false`: the program didn't ask for the mouse,
nothing was sent, and the event is free for something else, such as the wheel for the history. Give it all events also
then, so that it knows what is held when the program asks.

The place is in the view. Outside of it, it is the nearest cell; in the lines of the history, the first row of the
screen.

### terminal_look_back

```c fragment
void terminal_look_back(Terminal *terminal, int lines);
```

Moves the view through [the history](#the-history): up is positive, and it stops at both ends. 0 goes back to the newest
lines. While the other screen shows, it does nothing.

### terminal_cells

```c fragment
const TerminalCell *terminal_cells(Terminal *terminal);
```

All the cells of the view, `rows` times `columns`, row after row. They are good until the next call with this terminal. Only those
that changed are made again, so it costs little when little changed.

### terminal_cursor

```c fragment
typedef struct {
    int column, row; /* from 0 */
    bool visible;
} TerminalCursor;

void terminal_cursor(Terminal *terminal, TerminalCursor *cursor);
```

Where the cursor is in the view, and whether it shows: the program may hide it, or it is below the view.

### terminal_changed

```c fragment
bool terminal_changed(Terminal *terminal, int *first_row, int *last_row);
```

The rows of the view whose cells changed since the last time that it was asked, at first and after another size all of them. `false`:
none, and the two numbers stay as they were. A cursor that only moved doesn't count.

## Example

It gives a text to a terminal, and writes what it shows, without the colors:

```c
#include <stdio.h>
#include <string.h>

#include "terminal/terminal.h"

enum { COLUMNS = 20, ROWS = 2 };

static void to_program(void *data, const char *bytes, size_t size)
{
    (void)data;
    (void)bytes;
    printf("%zu bytes for the program\n", size);
}

int main(void)
{
    const char *text = "\x1b[1;31mred\x1b[0m and not\r\n\x1b[6n";
    Terminal *terminal;

    if (terminal_create(COLUMNS, ROWS, to_program, NULL, &terminal) != OK)
        return 1;
    terminal_write(terminal, text, strlen(text)); /* ESC [6n is a question */

    const TerminalCell *cells = terminal_cells(terminal);

    for (int i = 0; i < COLUMNS; i++)
        putchar((int)cells[i].character);
    printf("\nthe first ink is %d\n", cells[0].ink);
    terminal_close(terminal);
    return 0;
}
```

```
6 bytes for the program
red and not
the first ink is 9
```
