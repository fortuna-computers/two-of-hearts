/* All mice together, from what the drivers send to the messages of /dev/mouse/events: the speed, the steps of
 * the wheel, and the buttons that are held. No lock: only one thread uses it.
 * Full description: doc/internals/input.md */
#ifndef INPUT_MOUSE_H
#define INPUT_MOUSE_H

#include <stdbool.h>

#include "input/events.h"

#define WHEEL_STEPS 8 /* of one event of a driver, at most: each is a message */

typedef struct {
    const void *mouse;
    unsigned button;
    unsigned round; /* what events_press returned */
} ButtonHeld;

typedef struct {
    Events *to;
    int rest_x, rest_y; /* hundredths that no message had yet */
    ButtonHeld held[EVENTS_DEVICES]; /* from the oldest */
    unsigned held_count;
} Pointing;

/* The nearest one that a message can have. For an interrupt too. */
int movement_limit(int movement);

void pointing_init(Pointing *pointing, Events *to);

/* speed: a percentage. x and y: not beyond MOUSE_MOST. */
void pointing_moved(Pointing *pointing, unsigned speed, int x, int y);

/* mouse is only compared, and never NULL. */
void pointing_button(Pointing *pointing, const void *mouse, unsigned button, bool pressed);

/* Up is positive. */
void pointing_wheel(Pointing *pointing, int steps);

/* All that this mouse holds is released. NULL: all that any does. */
void pointing_gone(Pointing *pointing, const void *mouse);

#endif
