// From the bytes of a keyboard's reports to keys pressed and released. Pure functions.
// Keys are HID usage numbers of the page 0x07.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define KEYS_MAX 16                             // in one report, without the modifiers
#define KEYS_MAX_CHANGES (8 + 2 * KEYS_MAX)

// The usual layout: a byte of modifiers, maybe a reserved byte, then the keys, a byte each.
typedef struct {
    uint8_t report_id;
    uint8_t first_key;                          // the byte of the first key
    uint8_t key_count;
} keys_layout_t;

typedef struct {
    uint8_t modifiers;
    uint8_t keys[KEYS_MAX];                     // 0: nothing
} keys_state_t;

typedef struct {
    uint8_t key;
    bool pressed;
} keys_change_t;

// Finds the keyboard's report in a report map. False if none has the usual layout.
bool keys_find_layout(const uint8_t *map, size_t length, keys_layout_t *layout);

// Compares a report with the state before it, and updates the state. Gives the number of changes,
// releases first, or -1 if the report is too short or says that too many keys are down.
int keys_read(const keys_layout_t *layout, const uint8_t *report, size_t length,
              keys_state_t *state, keys_change_t changes[KEYS_MAX_CHANGES]);
