/* From the reports of a mouse to movement, button and wheel events, for USB and Bluetooth. Knows
 * nothing of either. The caller holds the lock that keeps the device there while a report is
 * read. */
#ifndef HID_MOUSE_H
#define HID_MOUSE_H

#include "devices/mouse.h"

/* Where a value is in the report. No bits: the mouse doesn't have it. */
typedef struct {
    uint16_t bit;
    uint8_t bits;
} HidField;

/* All zeros: no button held, and no layout yet, so reports do nothing. */
typedef struct {
    uint8_t report_id; /* 0: the reports have no number */
    HidField buttons;  /* one bit each */
    HidField x, y, wheel;
    uint32_t held; /* bit 0 is button 1 */
} HidMouse;

/* Finds the layout in a report description. No button is held. False if there is no relative
 * movement (a touch screen has only positions), or if the description uses what this simple reader
 * doesn't know. */
bool hid_mouse_find_layout(HidMouse *, const uint8_t *map, size_t length);

/* Sends the movement, then the buttons that changed since the last report, then the wheel.
 * `report` begins with its number, if the mouse's reports have one, as USB gives it. Another
 * report, or one that is too short, does nothing. */
void hid_mouse_report(HidMouse *, Device *, const uint8_t *report, size_t length);

#endif
