#include "input/mouse.h"

#include <string.h>

/* ---- Moving ---- */

int movement_limit(int movement)
{
    if (movement > MOUSE_MOST)
        return MOUSE_MOST;
    return movement < -MOUSE_MOST ? -MOUSE_MOST : movement;
}

/* What is left of the division stays in *rest, so that a slow movement isn't lost at a low speed. */
static int at_speed(int movement, unsigned speed, int *rest)
{
    int hundredths = movement * (int)speed + *rest;

    *rest = hundredths % 100;
    return hundredths / 100;
}

void pointing_moved(Pointing *p, unsigned speed, int x, int y)
{
    x = at_speed(x, speed, &p->rest_x);
    y = at_speed(y, speed, &p->rest_y);
    while (x != 0 || y != 0) {
        Message m = { .kind = MESSAGE_MOVE, .x = (int16_t)movement_limit(x),
                      .y = (int16_t)movement_limit(y) };

        x -= m.x;
        y -= m.y;
        events_send(p->to, &m);
    }
}

void pointing_wheel(Pointing *p, int steps)
{
    const Message m = { .kind = MESSAGE_WHEEL, .name = "w", .sign = steps > 0 ? '+' : '-' };

    for (int i = 0; i < WHEEL_STEPS && (steps > 0 ? i < steps : -i > steps); i++)
        events_send(p->to, &m);
}

/* ---- Buttons ---- */

/* Its place in held, or held_count. */
static unsigned find(const Pointing *p, const void *mouse, unsigned button)
{
    unsigned i = 0;

    while (i < p->held_count && (p->held[i].mouse != mouse || p->held[i].button != button))
        i++;
    return i;
}

static void press(Pointing *p, const void *mouse, unsigned button)
{
    if (p->held_count == EVENTS_DEVICES)
        return;
    Message m = message_of_button(button, true);
    p->held[p->held_count++] =
        (ButtonHeld){ .mouse = mouse, .button = button, .round = events_press(p->to, &m) };
}

static void release(Pointing *p, unsigned i)
{
    ButtonHeld was = p->held[i];
    Message m = message_of_button(was.button, false);

    p->held_count--;
    memmove(&p->held[i], &p->held[i + 1], (p->held_count - i) * sizeof p->held[0]);
    events_release(p->to, &m, was.round);
}

void pointing_button(Pointing *p, const void *mouse, unsigned button, bool pressed)
{
    unsigned i = find(p, mouse, button);
    bool is_held = i < p->held_count;

    if (button < 1 || button > MOUSE_BUTTONS)
        return;
    if (pressed && !is_held)
        press(p, mouse, button);
    else if (!pressed && is_held)
        release(p, i);
}

void pointing_gone(Pointing *p, const void *mouse)
{
    for (unsigned i = p->held_count; i-- > 0;)
        if (!mouse || p->held[i].mouse == mouse)
            release(p, i);
}

void pointing_init(Pointing *p, Events *to)
{
    *p = (Pointing){ .to = to };
}
