#include "input/message.h"

#include <string.h>

#include "utilities/utf8.h"

static const char held_letters[] = "scaw"; /* the bits of HELD_, from the lowest */
#define HELD_LETTERS (sizeof held_letters - 1)

size_t message_write(const Message *message, char text[MESSAGE_SIZE])
{
    size_t size = strlen(message->name);

    memcpy(text, message->name, size);
    text[size++] = message->sign;
    for (size_t i = 0; i < HELD_LETTERS; i++)
        if (message->held & (1u << i))
            text[size++] = held_letters[i];
    if (message->character != 0) {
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

Error message_read(const char *text, size_t size, Message *message)
{
    size_t sign = 1; /* the first byte is always of the name, which may be "+" */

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
    message->character = 0;
    if (!read_held(held, held_size, &message->held) ||
        (space && !read_character(space + 1, left - held_size - 1, &message->character)))
        return ERROR_BAD_REQUEST;
    return OK;
}
