/* base2h: the keyboard. Full description: doc/developer/b2h-keyboard.md
 *
 * All keyboards of the computer are one, and only one program at a time reads it. */
#ifndef BASE2H_KEYBOARD_H
#define BASE2H_KEYBOARD_H

#include <stddef.h>
#include <stdint.h>

#include "error.h"
#include "program-types.h" /* Handle */

/* The library exports what is declared from here on, and nothing else of its own. */
#pragma GCC visibility push(default)

/* The keys that have a name in place of a character. They begin after the last character of Unicode, and the values
 * never change: new ones only come at the end. */
enum {
    B2H_KEY_ENTER = 0x110000,
    B2H_KEY_ESCAPE,
    B2H_KEY_BACKSPACE,
    B2H_KEY_TAB,
    B2H_KEY_SPACE,
    B2H_KEY_CAPS_LOCK,
    B2H_KEY_SCROLL_LOCK,
    B2H_KEY_NUM_LOCK,
    B2H_KEY_F1,
    B2H_KEY_F2,
    B2H_KEY_F3,
    B2H_KEY_F4,
    B2H_KEY_F5,
    B2H_KEY_F6,
    B2H_KEY_F7,
    B2H_KEY_F8,
    B2H_KEY_F9,
    B2H_KEY_F10,
    B2H_KEY_F11,
    B2H_KEY_F12,
    B2H_KEY_F13,
    B2H_KEY_F14,
    B2H_KEY_F15,
    B2H_KEY_F16,
    B2H_KEY_F17,
    B2H_KEY_F18,
    B2H_KEY_F19,
    B2H_KEY_F20,
    B2H_KEY_F21,
    B2H_KEY_F22,
    B2H_KEY_F23,
    B2H_KEY_F24,
    B2H_KEY_PRINT_SCREEN,
    B2H_KEY_PAUSE,
    B2H_KEY_INSERT,
    B2H_KEY_HOME,
    B2H_KEY_END,
    B2H_KEY_PAGE_UP,
    B2H_KEY_PAGE_DOWN,
    B2H_KEY_DELETE,
    B2H_KEY_LEFT,
    B2H_KEY_RIGHT,
    B2H_KEY_UP,
    B2H_KEY_DOWN,
    B2H_KEY_MENU,
    B2H_KEY_LEFT_CTRL,
    B2H_KEY_LEFT_SHIFT,
    B2H_KEY_LEFT_ALT,
    B2H_KEY_LEFT_WINDOWS,
    B2H_KEY_RIGHT_CTRL,
    B2H_KEY_RIGHT_SHIFT,
    B2H_KEY_RIGHT_ALT,
    B2H_KEY_RIGHT_WINDOWS,
    B2H_KEY_PAD_0, /* the number pad */
    B2H_KEY_PAD_1,
    B2H_KEY_PAD_2,
    B2H_KEY_PAD_3,
    B2H_KEY_PAD_4,
    B2H_KEY_PAD_5,
    B2H_KEY_PAD_6,
    B2H_KEY_PAD_7,
    B2H_KEY_PAD_8,
    B2H_KEY_PAD_9,
    B2H_KEY_PAD_POINT,
    B2H_KEY_PAD_DIVIDE,
    B2H_KEY_PAD_MULTIPLY,
    B2H_KEY_PAD_MINUS,
    B2H_KEY_PAD_PLUS,
    B2H_KEY_PAD_ENTER,
    B2H_KEY_PAD_EQUALS,
    B2H_KEY_PAD_COMMA,
};

enum { B2H_SHIFT = 1, B2H_CTRL = 2, B2H_ALT = 4, B2H_WINDOWS = 8 };

typedef enum { B2H_PRESSED, B2H_REPEATED, B2H_RELEASED } B2hKeyAction;

typedef struct {
    int key; /* the character printed on it, such as 'A', or B2H_KEY_... */
    B2hKeyAction action;
    unsigned held;      /* B2H_SHIFT and the others, after the event */
    uint32_t character; /* that it types, in Unicode; 0: none */
} B2hKeyEvent;

/* The keyboard, while it is being read. */
typedef struct B2hKeyboard B2hKeyboard;

/* ERROR_IN_USE: somebody reads it. After an error it is NULL. */
Error b2h_keyboard_open(B2hKeyboard **keyboard);

/* The next event. ERROR_STREAM_LOST, once: events were lost; forget what is held. */
Error b2h_keyboard_read(B2hKeyboard *keyboard, B2hKeyEvent *event, uint32_t limit_ms);

/* For res2h_wait, to read: ready when there is something to read. Not to be closed. */
Handle *b2h_keyboard_handle(B2hKeyboard *keyboard);

void b2h_keyboard_close(B2hKeyboard *keyboard); /* NULL does nothing */

/* The layout of the whole computer, such as "br". ERROR_BAD_REQUEST: it doesn't fit in size. */
Error b2h_keyboard_get_layout(char *to, size_t size);

/* It is kept through restarts. ERROR_BAD_REQUEST: there is no such layout. */
Error b2h_keyboard_set_layout(const char *layout);

#pragma GCC visibility pop

#endif
