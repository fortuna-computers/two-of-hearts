/* From the reports of a keyboard to key events, for USB and Bluetooth. Knows nothing of either.
 * The caller holds the lock that keeps the device there while a report is read. */
#ifndef HID_KEYBOARD_H
#define HID_KEYBOARD_H

#include "devices/keyboard.h"

#define HID_KEYS_MAX 16 /* in one report, without the modifiers */

/* The layout is the usual one: a byte of modifiers, maybe a reserved byte, then the keys, a byte
 * each. All zeros: no key held, and no layout yet, so reports do nothing. */
typedef struct {
    uint8_t report_id; /* which of the keyboard's reports has the keys; 0: they have no number */
    uint8_t first_key; /* the byte of the first key */
    uint8_t key_count;
    uint8_t modifiers;          /* held: bit 0 is the key 0xE0 */
    uint8_t keys[HID_KEYS_MAX]; /* held; 0: nothing */
} HidKeyboard;

/* Takes the layout of the boot protocol, the same for every keyboard: 8 bytes, 6 keys. No key is
 * held. */
void hid_keyboard_boot(HidKeyboard *);

/* Finds the layout in a report description. No key is held. False if no report has the usual
 * layout. */
bool hid_keyboard_find_layout(HidKeyboard *, const uint8_t *map, size_t length);

/* Sends an event for each key that changed since the last report, releases first. `report` is
 * without its number, as Bluetooth gives it; the caller chooses by `report_id`. One that is too
 * short, or says that too many keys are down, changes nothing. */
void hid_keyboard_report(HidKeyboard *, Device *, const uint8_t *report, size_t length);

#endif
