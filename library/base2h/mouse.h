/* base2h: the mouse. Full description: doc/developer/b2h-mouse.md
 *
 * All mice of the computer are one, and only one program at a time reads it. */
#ifndef BASE2H_MOUSE_H
#define BASE2H_MOUSE_H

#include <stdint.h>

#include "error.h"
#include "program-types.h" /* Handle */

/* The library exports what is declared from here on, and nothing else of its own. */
#pragma GCC visibility push(default)

typedef enum {
    B2H_MOUSE_MOVED,  /* by x and y; right and down are positive */
    B2H_MOUSE_PLACED, /* the pointer is now at x and y */
    B2H_MOUSE_PRESSED,
    B2H_MOUSE_RELEASED,
    B2H_MOUSE_WHEEL,
} B2hMouseAction;

/* What isn't of the action is 0. */
typedef struct {
    B2hMouseAction action;
    int x, y;
    int button; /* 1 left, 2 right, 3 middle, 4 to 32 */
    int wheel;  /* 1 up, -1 down */
} B2hMouseEvent;

/* The mouse, while it is being read. */
typedef struct B2hMouse B2hMouse;

/* ERROR_IN_USE: somebody reads it. After an error it is NULL. */
Error b2h_mouse_open(B2hMouse **mouse);

/* The next event. ERROR_STREAM_LOST, once: events were lost; forget what is held. */
Error b2h_mouse_read(B2hMouse *mouse, B2hMouseEvent *event, uint32_t limit_ms);

/* For res2h_wait, to read: ready when there is something to read. Not to be closed. */
Handle *b2h_mouse_handle(B2hMouse *mouse);

void b2h_mouse_close(B2hMouse *mouse); /* NULL does nothing */

#pragma GCC visibility pop

#endif
