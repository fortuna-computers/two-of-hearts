/* Mice. Full description: doc/internals/drivers.md */
#ifndef DEVICES_MOUSE_H
#define DEVICES_MOUSE_H

#include "driver.h"

/* ---- Filled in by the driver ---- */
typedef struct {
    Driver common;
} MouseDriver;

/* ---- Filled in by the module ---- */
typedef struct {
    DeviceEvents common;
    void (*move_event)(Device *, int x, int y);
    void (*button_event)(Device *, unsigned button, bool pressed);
    void (*wheel_event)(Device *, int steps);
} MouseEvents;

/* The mouse has no calls, only events, all possibly in an interrupt. If the mouse reports a
 * movement and a click together, the movement is sent first. */

/* ---- Events: from the driver to the module, possibly in an interrupt ---- */

/* The mouse moved this much since the last event. Right and down are positive. */
static inline void mouse_move_event(Device *d, int x, int y)
{
    DEVICE_EVENT(MouseEvents, d, move_event, (d, x, y));
}

/* A button went down or up. 1 is left, 2 right, 3 middle; others follow from 4. */
static inline void mouse_button_event(Device *d, unsigned button, bool pressed)
{
    DEVICE_EVENT(MouseEvents, d, button_event, (d, button, pressed));
}

/* The wheel turned this many steps. Up (away from the hand) is positive. */
static inline void mouse_wheel_event(Device *d, int steps)
{
    DEVICE_EVENT(MouseEvents, d, wheel_event, (d, steps));
}

#endif
