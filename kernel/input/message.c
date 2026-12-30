#include "input/message.h"

#include <stdio.h>
#include <string.h>

#include "utilities/utf8.h"

static const char held_letters[] = "scaw"; /* the bits of HELD_, from the lowest */
#define HELD_LETTERS (sizeof held_letters - 1)

static const char main_buttons[] = "lrm"; /* the names of the first ones, in the drivers' order */
#define MAIN_BUTTONS (sizeof main_buttons - 1)

static size_t write_numbers(const Message *message, char text[MESSAGE_SIZE])
{
    char with_zero[MESSAGE_SIZE + 1];
    int size = snprintf(with_zero, sizeof with_zero, "%s%d %d", message->kind == MESSAGE_PLACE ? "@" : "",
                        message->x, message->y);

    memcpy(text, with_zero, (size_t)size);
    return (size_t)size;
}

size_t message_write(const Message *message, char text[MESSAGE_SIZE])
{
    if (message->kind == MESSAGE_MOVE || message->kind == MESSAGE_PLACE)
        return write_numbers(message, text);

    size_t size = strlen(message->name);

    memcpy(text, message->name, size);
    text[size++] = message->sign;
    for (size_t i = 0; i < HELD_LETTERS; i++)
        if (message->held & (1u << i))
            text[size++] = held_letters[i];
    if (message->kind == MESSAGE_KEY && message->character != 0) {
        text[size++] = ' ';
        size += utf8_encode(message->character, text + size);
    }
    return size;
}

/* All of it is one character that can be shown, or a space. */
static bool read_character(const char *text, size_t size, uint32_t *character)
{
    return size > 0 && utf8_decode(text, size, character) == size && *character != UTF8_INVALID &&
           *character >= ' ' && !(*character >= 0x7f && *character < 0xa0);
}

static bool read_name(const char *text, size_t size, char name[KEY_NAME_SIZE])
{
    uint32_t character;

    if (size >= KEY_NAME_SIZE)
        return false;
    memcpy(name, text, size);
    name[size] = '\0';
    return read_character(text, size, &character) || key_is_fixed_name(name);
}

static bool read_held(const char *text, size_t size, uint8_t *held)
{
    *held = 0;
    for (size_t i = 0; i < size; i++) {
        const char *letter = memchr(held_letters, text[i], HELD_LETTERS);
        uint8_t bit = letter ? (uint8_t)(1u << (letter - held_letters)) : 0;

        if (bit == 0 || (*held & bit))
            return false;
        *held |= bit;
    }
    return true;
}

Error message_read_key(const char *text, size_t size, Message *message)
{
    size_t sign = 1; /* the first byte is always of the name, which may be "+" */

    *message = (Message){ .kind = MESSAGE_KEY };
    if (size > MESSAGE_SIZE)
        return ERROR_BAD_REQUEST;
    while (sign < size && !memchr("+-*", text[sign], 3))
        sign++;
    if (sign >= size || !read_name(text, sign, message->name))
        return ERROR_BAD_REQUEST;
    message->sign = text[sign];

    const char *held = text + sign + 1;
    size_t left = size - sign - 1;
    const char *space = memchr(held, ' ', left);
    size_t held_size = space ? (size_t)(space - held) : left;
    if (!read_held(held, held_size, &message->held) ||
        (space && !read_character(space + 1, left - held_size - 1, &message->character)))
        return ERROR_BAD_REQUEST;
    return OK;
}

/* ---- The mouse ---- */

Message message_of_button(unsigned button, bool pressed)
{
    Message message = { .kind = MESSAGE_BUTTON, .sign = pressed ? '+' : '-' };

    if (button <= MAIN_BUTTONS)
        message.name[0] = main_buttons[button - 1];
    else
        snprintf(message.name, sizeof message.name, "%u", button % 100); /* two digits always fit */
    return message;
}

/* All of it is one whole number, not beyond MOUSE_MOST. */
static bool read_number(const char *text, size_t size, int *number)
{
    size_t i = size > 0 && text[0] == '-' ? 1 : 0;
    int value = 0;

    if (i == size)
        return false;
    for (; i < size; i++) {
        if (text[i] < '0' || text[i] > '9')
            return false;
        value = value * 10 + (text[i] - '0');
        if (value > MOUSE_MOST)
            return false;
    }
    *number = text[0] == '-' ? -value : value;
    return true;
}

/* "12 -3", without the "@" of a position. */
static bool read_numbers(const char *text, size_t size, Message *message)
{
    const char *space = memchr(text, ' ', size);
    int x, y;

    if (!space || !read_number(text, (size_t)(space - text), &x) ||
        !read_number(space + 1, size - (size_t)(space - text) - 1, &y))
        return false;
    message->x = (int16_t)x;
    message->y = (int16_t)y;
    return true;
}

/* The button with this name, or 0. The first ones have only their letter. */
static unsigned read_button(const char *text, size_t size)
{
    const char *letter = size == 1 ? memchr(main_buttons, text[0], MAIN_BUTTONS) : NULL;
    int number;

    if (letter)
        return (unsigned)(letter - main_buttons) + 1;
    if (!read_number(text, size, &number) || number <= (int)MAIN_BUTTONS || number > MOUSE_BUTTONS)
        return 0;
    return (unsigned)number;
}

Error message_read_mouse(const char *text, size_t size, Message *message)
{
    *message = (Message){ .kind = MESSAGE_MOVE };
    if (size < 2 || size > MESSAGE_SIZE)
        return ERROR_BAD_REQUEST;
    if (text[0] == '@') {
        message->kind = MESSAGE_PLACE;
        return read_numbers(text + 1, size - 1, message) && message->x >= 0 && message->y >= 0
                   ? OK : ERROR_BAD_REQUEST;
    }
    if (read_numbers(text, size, message))
        return OK;

    const char sign = text[size - 1];
    if (sign != '+' && sign != '-')
        return ERROR_BAD_REQUEST;
    if (size == 2 && text[0] == 'w') {
        *message = (Message){ .kind = MESSAGE_WHEEL, .name = "w", .sign = sign };
        return OK;
    }
    unsigned button = read_button(text, size - 1);
    if (button == 0)
        return ERROR_BAD_REQUEST;
    *message = message_of_button(button, sign == '+');
    return OK;
}
