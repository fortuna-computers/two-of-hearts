/* The items of a HID report description: what hid-keyboard.c and hid-mouse.c share. */
#ifndef HID_ITEM_H
#define HID_ITEM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The kinds of items: their first byte without the two bits of the size. */
enum {
    HID_USAGE_PAGE = 0x04,
    HID_USAGE = 0x08,
    HID_USAGE_MIN = 0x18,
    HID_REPORT_SIZE = 0x74,
    HID_INPUT = 0x80,
    HID_REPORT_ID = 0x84,
    HID_OUTPUT = 0x90,
    HID_REPORT_COUNT = 0x94,
    HID_COLLECTION = 0xA0,
    HID_PUSH = 0xA4,
    HID_FEATURE = 0xB0,
    HID_POP = 0xB4,
    HID_END_COLLECTION = 0xC0,
};

/* Bits of an HID_INPUT. */
enum { HID_CONSTANT = 0x01, HID_VARIABLE = 0x02, HID_RELATIVE = 0x04 };

/* The longest report we understand. */
#define HID_REPORT_BITS_MAX (64 * 8)

typedef struct {
    uint8_t kind;
    uint8_t size; /* of the value, in bytes: 0, 1, 2 or 4 */
    uint32_t value;
} HidItem;

/* Reads the item at `*at`, which must be before the end, and moves `*at` to the next one. False if
 * it is cut by the end, or is a long item, which no keyboard or mouse uses. */
bool hid_read_item(const uint8_t *map, size_t length, size_t *at, HidItem *item);

/* The bit after a field that begins at `bit`. Any place beyond HID_REPORT_BITS_MAX becomes the
 * first one there, so that it never overflows. */
uint32_t hid_field_end(uint32_t bit, uint32_t size, uint32_t count);

#endif
