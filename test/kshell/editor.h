/* For the tests of the editor: keys at random, the same at each run, and a text of its own. */
#ifndef TEST_KSHELL_EDITOR_H
#define TEST_KSHELL_EDITOR_H

#include <string.h>

#include "internal.h"
#include "platform.h"

static uint32_t random_state = 1;

static unsigned random_below(unsigned limit)
{
    random_state = random_state * 1664525u + 1013904223u;
    return (random_state >> 16) % limit;
}

/* Mostly characters, but the text doesn't grow for ever: cuts take whole lines. */
static KshellKey random_key(void)
{
    static const KshellKey keys[] = {
        'a', 'b', ' ', 0xe3, 0x20ac, 0x1f600, KEY_TAB, KEY_ENTER, KEY_ENTER,
        KEY_BACKSPACE, KEY_BACKSPACE, KEY_DELETE, KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_UP, KEY_DOWN,
        KEY_HOME, KEY_END, KEY_PAGE_UP, KEY_PAGE_DOWN, KEY_CTRL('K'), KEY_CTRL('U'), KEY_ESCAPE,
    };
    static KshellKey last = 'a';

    if (random_below(3) == 0) /* several in a row */
        return last;
    last = random_below(3) == 0 ? 'c' : keys[random_below(sizeof keys / sizeof keys[0])];
    return last;
}

/* A copy on the heap, as editor_open wants it. */
static char *heap_text(const char *text)
{
    size_t size = strlen(text);
    char *copy = mem_alloc(size + 1);

    if (copy)
        memcpy(copy, text, size);
    return copy;
}

#endif
