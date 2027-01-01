/* base2h: the mouse, as the texts of /dev/mouse/events: doc/internals/input.md. */
#include "mouse.h"

#include <stdlib.h>
#include <string.h>

#include "events.h"

#define MOST 32767 /* of a number in a message */

struct B2hMouse {
    Events events;
};

/* All of the text is one whole number. */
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
        if (value > MOST)
            return false;
    }
    *number = text[0] == '-' ? -value : value;
    return true;
}

/* "12 -3" */
static bool read_numbers(const char *text, size_t size, int *x, int *y)
{
    const char *space = memchr(text, ' ', size);

    return space && read_number(text, (size_t)(space - text), x) &&
           read_number(space + 1, size - (size_t)(space - text) - 1, y);
}

/* "l+", "12+": the button's number, or 0. The first three have a letter. */
static int read_button(const char *text, size_t size)
{
    static const char main_buttons[] = "lrm";
    const char *letter = size == 1 ? memchr(main_buttons, text[0], 3) : NULL;
    int number;

    if (letter)
        return (int)(letter - main_buttons) + 1;
    return read_number(text, size, &number) && number > 3 && number <= 32 ? number : 0;
}

static bool understand(const char *text, size_t size, void *to)
{
    B2hMouseEvent event = { 0 };

    if (size < 2)
        return false;
    if (text[0] == '@') {
        event.action = B2H_MOUSE_PLACED;
        if (!read_numbers(text + 1, size - 1, &event.x, &event.y))
            return false;
    } else if (read_numbers(text, size, &event.x, &event.y)) {
        event.action = B2H_MOUSE_MOVED;
    } else {
        char sign = text[size - 1];

        if (sign != '+' && sign != '-')
            return false;
        if (size == 2 && text[0] == 'w') {
            event.action = B2H_MOUSE_WHEEL;
            event.wheel = sign == '+' ? 1 : -1;
        } else {
            event.action = sign == '+' ? B2H_MOUSE_PRESSED : B2H_MOUSE_RELEASED;
            event.button = read_button(text, size - 1);
            if (event.button == 0)
                return false;
        }
    }
    *(B2hMouseEvent *)to = event;
    return true;
}

Error b2h_mouse_open(B2hMouse **mouse)
{
    B2hMouse *m = malloc(sizeof *m);

    *mouse = NULL;
    if (!m)
        return ERROR_NO_MEMORY;

    Error e = events_open("/dev/mouse/events", &m->events);

    if (e != OK) {
        free(m);
        return e;
    }
    *mouse = m;
    return OK;
}

Error b2h_mouse_read(B2hMouse *mouse, B2hMouseEvent *event, uint32_t limit_ms)
{
    return events_read(&mouse->events, understand, event, limit_ms);
}

Handle *b2h_mouse_handle(B2hMouse *mouse)
{
    return HANDLE(mouse->events.stream);
}

void b2h_mouse_close(B2hMouse *mouse)
{
    if (!mouse)
        return;
    events_close(&mouse->events);
    free(mouse);
}
