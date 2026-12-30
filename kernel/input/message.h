/* The texts of /dev/keyboard/events, such as "A+s A", and of /dev/mouse/events, such as "12 -3": made from
 * a Message, and checked when somebody writes one. Full description: doc/internals/input.md */
#ifndef INPUT_MESSAGE_H
#define INPUT_MESSAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"
#include "input/key.h"

#define MESSAGE_SIZE 16 /* the longest that is accepted. Without a zero, as they have none */

/* What is held after the event. In the text they are "scaw", in this order. */
enum { HELD_SHIFT = 1, HELD_CTRL = 2, HELD_ALT = 4, HELD_WINDOWS = 8 };

/* A key and a button are held until their release, and all else is over at once. */
typedef enum { MESSAGE_KEY, MESSAGE_BUTTON, MESSAGE_WHEEL, MESSAGE_MOVE, MESSAGE_PLACE } MessageKind;

#define MOUSE_MOST 32767 /* of a movement or a position, in each direction */
#define MOUSE_BUTTONS 32

typedef struct {
    uint8_t kind;             /* MessageKind */
    char name[KEY_NAME_SIZE]; /* of a key, a button or the wheel */
    char sign;                /* with a name. '+': pressed, '*': repeated, '-': released */
    uint8_t held;             /* HELD_ bits, of a key */
    union {
        uint32_t character; /* of a key; 0: none */
        struct {
            int16_t x, y; /* of a movement or a position */
        };
    };
} Message;

/* Returns its size. */
size_t message_write(const Message *message, char text[MESSAGE_SIZE]);

/* 1 to MOUSE_BUTTONS, as the drivers number them. */
Message message_of_button(unsigned button, bool pressed);

/* What is written to the keyboard's stream, and to the mouse's. ERROR_BAD_REQUEST: it isn't one. */
Error message_read_key(const char *text, size_t size, Message *message);
Error message_read_mouse(const char *text, size_t size, Message *message);

#endif
