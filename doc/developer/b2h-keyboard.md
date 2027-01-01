# b2h-keyboard.h

The keyboard: each key that is pressed, repeated and released, and the layout (`library/base2h/keyboard.h`).

```c fragment
#include "base2h/base2h.h"
```

It is in `base2h.1`, in `/rom/lib`.

- [What holds for all](#what-holds-for-all)
- [Keys](#keys)
- [Functions](#functions)
- [Example](#example)

## What holds for all

All keyboards of the computer are one, and **only one program reads it** at a time. Errors are the kernel's
[`Error`](../user/api.md#errors). A layout says which characters the keys type: [Layouts](../internals/input.md#layouts).

```c fragment
enum { B2H_SHIFT = 1, B2H_CTRL = 2, B2H_ALT = 4, B2H_WINDOWS = 8 };
typedef enum { B2H_PRESSED, B2H_REPEATED, B2H_RELEASED } B2hKeyAction;

typedef struct {
    int key;               /* 'A', or B2H_KEY_... */
    B2hKeyAction action;
    unsigned held;         /* B2H_SHIFT and the others, after the event */
    uint32_t character;    /* Unicode; 0: none */
} B2hKeyEvent;
```

A program that wants text takes the `character` of what is pressed and repeated. A game takes what is pressed and
released, by `key`, and ignores what repeats. A release has the character of its press. With Ctrl, Alt or Windows held
there is no character.

## Keys

`key` is the character printed on the key, a letter as its capital: `'A'`, `'1'`, `0xC7` for `Ç`, `'+'`. It follows the
layout. The other keys have a number after the last character of Unicode, which never changes:

| Keys | `key` |
|---|---|
| Enter, Escape, Backspace, Tab, Space | `B2H_KEY_ENTER`, `_ESCAPE`, `_BACKSPACE`, `_TAB`, `_SPACE` |
| Caps Lock, Scroll Lock, Num Lock | `B2H_KEY_CAPS_LOCK`, `_SCROLL_LOCK`, `_NUM_LOCK` |
| F1 to F24 | `B2H_KEY_F1` to `B2H_KEY_F24` |
| Print Screen, Pause, Insert | `B2H_KEY_PRINT_SCREEN`, `_PAUSE`, `_INSERT` |
| Home, End, Page Up, Page Down, Delete | `B2H_KEY_HOME`, `_END`, `_PAGE_UP`, `_PAGE_DOWN`, `_DELETE` |
| Arrows | `B2H_KEY_LEFT`, `_RIGHT`, `_UP`, `_DOWN` |
| Menu | `B2H_KEY_MENU` |
| Ctrl, Shift, Alt, Windows | `B2H_KEY_LEFT_CTRL`, `_LEFT_SHIFT`, `_LEFT_ALT`, `_LEFT_WINDOWS`, and `_RIGHT_...` |
| Number pad | `B2H_KEY_PAD_0` to `_PAD_9`, `_PAD_POINT`, `_PAD_DIVIDE`, `_PAD_MULTIPLY`, `_PAD_MINUS`, `_PAD_PLUS`, `_PAD_ENTER`, `_PAD_EQUALS`, `_PAD_COMMA` |

With Num Lock off, or Shift held, a key of the number pad is what it then does, such as `B2H_KEY_HOME`.

## Functions

- [b2h_keyboard_open](#b2h_keyboard_open), [b2h_keyboard_read](#b2h_keyboard_read)
- [b2h_keyboard_handle](#b2h_keyboard_handle), [b2h_keyboard_close](#b2h_keyboard_close)
- [b2h_keyboard_get_layout, b2h_keyboard_set_layout](#b2h_keyboard_get_layout-b2h_keyboard_set_layout)

## b2h_keyboard_open

### Synopsis

```c fragment
Error b2h_keyboard_open(B2hKeyboard **keyboard);
```

### Description

Begins to read the keyboard. Keys that were pressed before don't come, but a Shift that was already held counts.

### Return value

`OK`, and `*keyboard`, which is NULL after an error. `ERROR_IN_USE` if somebody reads it.

## b2h_keyboard_read

### Synopsis

```c fragment
Error b2h_keyboard_read(B2hKeyboard *keyboard, B2hKeyEvent *event,
                        uint32_t limit_ms);
```

### Description

The next event, waiting at most `limit_ms`: 0 only tries, `FOREVER` has no limit.

### Return value

`OK`. `ERROR_TIME_LIMIT`: nothing came. `ERROR_STREAM_LOST`, once, when the program fell behind and events were lost:
forget what is held. After it come the releases of what the program takes for held.

## b2h_keyboard_handle

### Synopsis

```c fragment
Handle *b2h_keyboard_handle(B2hKeyboard *keyboard);
```

### Description

For [`res2h_wait`](res2h.md#res2h_wait), with `WAIT_READ`. When it is ready, `b2h_keyboard_read` with limit 0. It is not
to be closed.

## b2h_keyboard_close

### Synopsis

```c fragment
void b2h_keyboard_close(B2hKeyboard *keyboard);
```

### Description

Ends the reading. NULL does nothing.

## b2h_keyboard_get_layout, b2h_keyboard_set_layout

### Synopsis

```c fragment
Error b2h_keyboard_get_layout(char *to, size_t size);
Error b2h_keyboard_set_layout(const char *layout);
```

### Description

The layout of the whole computer, such as `us` or `br`. A new one counts from the next key on, and is kept through
restarts. No keyboard has to be open.

### Return value

`OK`. `ERROR_BAD_REQUEST`: it doesn't fit in `size`, or there is no such layout.

## Example

Writes what is typed until Escape:

```c
#include "base2h/base2h.h"
#include "res2h/res2h.h"

int main(void)
{
    Stream *output = b2h_program_output();
    B2hKeyboard *keyboard;
    B2hKeyEvent event;

    if (b2h_keyboard_open(&keyboard) != OK)
        return 1;
    while (b2h_keyboard_read(keyboard, &event, FOREVER) == OK && event.key != B2H_KEY_ESCAPE)
        if (event.action != B2H_RELEASED && event.character > 0 && event.character < 128) {
            char c = (char)event.character;

            res2h_stream_write(output, &c, 1, NULL, FOREVER);
        }
    b2h_keyboard_close(keyboard);
    return 0;
}
```
