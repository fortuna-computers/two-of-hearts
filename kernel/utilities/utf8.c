#include "utilities/utf8.h"

size_t utf8_size(unsigned char first)
{
    if (first < 0x80)
        return 1;
    if (first >= 0xc2 && first < 0xe0)
        return 2;
    if (first >= 0xe0 && first < 0xf0)
        return 3;
    if (first >= 0xf0 && first < 0xf5)
        return 4;
    return 0;
}

static bool is_continuation(char c)
{
    return ((unsigned char)c & 0xc0) == 0x80;
}

size_t utf8_decode(const char *text, size_t size, uint32_t *character)
{
    static const uint32_t smallest[] = { 0, 0, 0x80, 0x800, 0x10000 };
    size_t bytes = utf8_size((unsigned char)text[0]);

    *character = UTF8_INVALID;
    if (bytes == 0 || bytes > size)
        return 1;
    if (bytes == 1) {
        *character = (unsigned char)text[0];
        return 1;
    }
    uint32_t c = (unsigned char)text[0] & (0x7fu >> bytes);
    for (size_t i = 1; i < bytes; i++) {
        if (!is_continuation(text[i]))
            return 1;
        c = c << 6 | ((unsigned char)text[i] & 0x3f);
    }
    /* Written with more bytes than needed, half of a UTF-16 pair, or too large. */
    if (c < smallest[bytes] || (c >= 0xd800 && c < 0xe000) || c > 0x10ffff)
        return 1;
    *character = c;
    return bytes;
}

size_t utf8_encode(uint32_t c, char *out)
{
    if (c < 0x80) {
        out[0] = (char)c;
        return 1;
    }
    if (c < 0x800) {
        out[0] = (char)(0xc0 | c >> 6);
        out[1] = (char)(0x80 | (c & 0x3f));
        return 2;
    }
    if (c < 0x10000) {
        out[0] = (char)(0xe0 | c >> 12);
        out[1] = (char)(0x80 | (c >> 6 & 0x3f));
        out[2] = (char)(0x80 | (c & 0x3f));
        return 3;
    }
    out[0] = (char)(0xf0 | c >> 18);
    out[1] = (char)(0x80 | (c >> 12 & 0x3f));
    out[2] = (char)(0x80 | (c >> 6 & 0x3f));
    out[3] = (char)(0x80 | (c & 0x3f));
    return 4;
}

size_t utf8_next(const char *text, size_t size, size_t at)
{
    uint32_t character;

    return at < size ? at + utf8_decode(text + at, size - at, &character) : size;
}

size_t utf8_previous(const char *text, size_t at)
{
    if (at == 0)
        return 0;
    at--;
    for (int i = 0; i < 3 && at > 0 && is_continuation(text[at]); i++)
        at--;
    return at;
}

bool utf8_valid(const char *text, size_t size)
{
    uint32_t character = 0;

    for (size_t at = 0; at < size && character != UTF8_INVALID;)
        at += utf8_decode(text + at, size - at, &character);
    return character != UTF8_INVALID;
}
