# b2h-mouse.h

The mouse: how it moves, its buttons and its wheel (`library/base2h/mouse.h`).

```c fragment
#include "base2h/base2h.h"
```

It is in `base2h.1`, in `/rom/lib`.

- [What holds for all](#what-holds-for-all)
- [Functions](#functions)
- [Example](#example)

## What holds for all

All mice of the computer are one, and **only one program reads it** at a time. Errors are the kernel's
[`Error`](../user/api.md#errors).

```c fragment
typedef enum { B2H_MOUSE_MOVED, B2H_MOUSE_PLACED, B2H_MOUSE_PRESSED,
               B2H_MOUSE_RELEASED, B2H_MOUSE_WHEEL } B2hMouseAction;

typedef struct {
    B2hMouseAction action;
    int x, y;              /* MOVED: how much; PLACED: where */
    int button;            /* 1 left, 2 right, 3 middle, 4 to 32 */
    int wheel;             /* 1 up, -1 down */
} B2hMouseEvent;
```

What isn't of the action is 0. In a movement, right and down are positive. A mouse only moves; a position comes from a
program that writes it, such as a test. Whoever draws the pointer keeps its position and which buttons are held.
Movements that wait are added into one, so a slow program loses nothing by a mouse that only moves.

## Functions

- [b2h_mouse_open](#b2h_mouse_open), [b2h_mouse_read](#b2h_mouse_read)
- [b2h_mouse_handle](#b2h_mouse_handle), [b2h_mouse_close](#b2h_mouse_close)

## b2h_mouse_open

### Synopsis

```c fragment
Error b2h_mouse_open(B2hMouse **mouse);
```

### Description

Begins to read the mouse.

### Return value

`OK`, and `*mouse`, which is NULL after an error. `ERROR_IN_USE` if somebody reads it.

## b2h_mouse_read

### Synopsis

```c fragment
Error b2h_mouse_read(B2hMouse *mouse, B2hMouseEvent *event,
                     uint32_t limit_ms);
```

### Description

The next event, waiting at most `limit_ms`: 0 only tries, `FOREVER` has no limit.

### Return value

`OK`. `ERROR_TIME_LIMIT`: nothing came. `ERROR_STREAM_LOST`, once, when the program fell behind and events were lost:
forget what is held. After it come the releases of what the program takes for held.

## b2h_mouse_handle

### Synopsis

```c fragment
Handle *b2h_mouse_handle(B2hMouse *mouse);
```

### Description

For [`res2h_wait`](res2h.md#res2h_wait), with `WAIT_READ`. When it is ready, `b2h_mouse_read` with limit 0. It is not
to be closed.

## b2h_mouse_close

### Synopsis

```c fragment
void b2h_mouse_close(B2hMouse *mouse);
```

### Description

Ends the reading. NULL does nothing.

## Example

Waits for the left button, for 10 seconds at most between two events:

```c
#include "base2h/base2h.h"

int main(void)
{
    B2hMouse *mouse;
    B2hMouseEvent event = { 0 };

    if (b2h_mouse_open(&mouse) != OK)
        return 1;
    while (b2h_mouse_read(mouse, &event, 10000) == OK)
        if (event.action == B2H_MOUSE_PRESSED && event.button == 1)
            break;
    b2h_mouse_close(mouse);
    return 0;
}
```
