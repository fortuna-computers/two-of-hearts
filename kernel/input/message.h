/* The texts of /dev/keyboard/events, such as "A+s A": made from a Message, and checked when somebody
 * writes one. Full description: doc/internals/input.md */
#ifndef INPUT_MESSAGE_H
#define INPUT_MESSAGE_H

#include <stddef.h>
#include <stdint.h>

#include "error.h"
#include "input/key.h"

#define MESSAGE_SIZE 16 /* the longest that is accepted. Without a zero, as they have none */

/* What is held after the event. In the text they are "scaw", in this order. */
enum { HELD_SHIFT = 1, HELD_CTRL = 2, HELD_ALT = 4, HELD_WINDOWS = 8 };

typedef struct {
    char name[KEY_NAME_SIZE];
    char sign;          /* '+': pressed, '*': repeated, '-': released */
    uint8_t held;       /* HELD_ bits */
    uint32_t character; /* 0: none */
} Message;

/* Returns its size. */
size_t message_write(const Message *message, char text[MESSAGE_SIZE]);

/* ERROR_BAD_REQUEST: it isn't one. */
Error message_read(const char *text, size_t size, Message *message);

#endif
