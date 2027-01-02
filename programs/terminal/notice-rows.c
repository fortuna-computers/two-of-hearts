/* See notice-rows.h. */
#include "notice-rows.h"

#include "utilities/utf8.h"

size_t notice_row_size(const char *text, size_t size, int width, size_t *next)
{
    size_t at = 0, space = 0; /* the last one; 0: none yet */
    uint32_t character;

    for (int column = 0; at < size && column < width; column++) {
        if (text[at] == ' ')
            space = at;
        at += utf8_decode(text + at, size - at, &character);
    }
    if (at < size && text[at] != ' ' && space > 0)
        at = space;
    *next = at;
    while (*next < size && text[*next] == ' ')
        ++*next;
    return at;
}
