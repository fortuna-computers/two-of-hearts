// The keyboard service (HID over GATT) of the connected keyboard, which must be encrypted.
// For the main task only; on a failure each function prints a FAILED line.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HID_CAPS_LOCK 0x02      // the light's bit in the output report

typedef struct {
    uint16_t attribute;         // where its notifications come from
    uint8_t id;                 // 0: the keyboard doesn't number its reports
    uint8_t type;               // 1 input, 2 output, 3 feature
    uint8_t properties;
    uint16_t switch_attribute;  // turns its notifications on; 0 if there is none
    uint16_t reference;         // tells ID and type; 0 if there is none
} hid_report_t;

// Finds and prints the reports and the report map, turns the input reports on, and prints the
// battery's level. After a reconnection in the same run what it read is still good.
bool hid_read(void);

const uint8_t *hid_map(size_t *length);

// The report behind an attribute, or NULL.
const hid_report_t *hid_find(uint16_t attribute);

// False, with no failure, if the keyboard has no lights.
bool hid_has_lights(uint8_t keyboard_id);

bool hid_set_lights(uint8_t keyboard_id, uint8_t lights);
