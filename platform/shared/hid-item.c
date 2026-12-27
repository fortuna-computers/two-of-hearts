#include "hid-item.h"

#define LONG_ITEM 0xFE

bool hid_read_item(const uint8_t *map, size_t length, size_t *at, HidItem *item)
{
    const uint8_t head = map[*at];
    const uint8_t size = (head & 3) == 3 ? 4 : head & 3;

    if (head == LONG_ITEM || size > length - *at - 1)
        return false;
    *item = (HidItem){ .kind = head & 0xFC, .size = size };
    for (size_t i = 0; i < size; i++)
        item->value |= (uint32_t)map[*at + 1 + i] << 8 * i;
    *at += 1 + size;
    return true;
}

uint32_t hid_field_end(uint32_t bit, uint32_t size, uint32_t count)
{
    /* The largest product leaves room for the bit in 64 bits. */
    const uint64_t end = bit + (uint64_t)size * count;

    return end > HID_REPORT_BITS_MAX ? HID_REPORT_BITS_MAX + 1 : (uint32_t)end;
}
