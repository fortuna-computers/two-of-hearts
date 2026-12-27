#include "hid-keyboard.h"

#include <string.h>

#include "hid-item.h"

#define PAGE_KEYBOARD 0x07
#define FIRST_MODIFIER 0xE0
#define LAST_MODIFIER 0xE7
#define FIRST_REAL_KEY 0x04 /* below it are error codes */

/* ---- The layout ---- */

typedef struct {
    uint32_t page, size, count, id, usage_min;
    uint32_t bit;   /* where the next field of this report starts */
    bool modifiers; /* seen in this report, in its first byte */
} MapState;

/* True when the field completes the usual layout. */
static bool add_input(MapState *state, uint32_t flags, HidKeyboard *keyboard)
{
    const uint32_t start = state->bit;

    state->bit = hid_field_end(start, state->size, state->count);
    if (state->page != PAGE_KEYBOARD || (flags & HID_CONSTANT))
        return false;
    if (flags & HID_VARIABLE) {
        state->modifiers |= start == 0 && state->size == 1 && state->count == 8 &&
                            state->usage_min == FIRST_MODIFIER;
        return false;
    }
    if (!state->modifiers || state->size != 8 || (start != 8 && start != 16) ||
        state->count == 0 || state->count > HID_KEYS_MAX)
        return false;
    keyboard->report_id = (uint8_t)state->id;
    keyboard->first_key = (uint8_t)(start / 8);
    keyboard->key_count = (uint8_t)state->count;
    return true;
}

void hid_keyboard_boot(HidKeyboard *keyboard)
{
    *keyboard = (HidKeyboard){ .first_key = 2, .key_count = 6 };
}

bool hid_keyboard_find_layout(HidKeyboard *keyboard, const uint8_t *map, size_t length)
{
    MapState state = { 0 };
    HidItem item;

    *keyboard = (HidKeyboard){ 0 };
    for (size_t at = 0; at < length;) {
        if (!hid_read_item(map, length, &at, &item))
            return false;
        switch (item.kind) {
        case HID_USAGE_PAGE: state.page = item.value; break;
        case HID_REPORT_SIZE: state.size = item.value; break;
        case HID_REPORT_COUNT: state.count = item.value; break;
        case HID_USAGE_MIN: state.usage_min = item.value; break;
        case HID_REPORT_ID: /* each report has its own fields */
            state.id = item.value;
            state.bit = 0;
            state.modifiers = false;
            break;
        case HID_INPUT:
            if (add_input(&state, item.value, keyboard))
                return true;
            break;
        }
    }
    return false;
}

/* ---- The reports ---- */

static bool has(const uint8_t keys[HID_KEYS_MAX], uint8_t key)
{
    return memchr(keys, key, HID_KEYS_MAX) != NULL;
}

static void send_modifiers(Device *d, unsigned bits, bool pressed)
{
    for (int i = 0; i < 8; i++)
        if (bits & 1u << i)
            keyboard_key_event(d, (uint16_t)(FIRST_MODIFIER + i), pressed);
}

/* Sends the keys that are in `from` and not in `other`. */
static void send_keys(Device *d, const uint8_t from[HID_KEYS_MAX],
                      const uint8_t other[HID_KEYS_MAX], bool pressed)
{
    for (int i = 0; i < HID_KEYS_MAX; i++)
        if (from[i] != 0 && !has(other, from[i]))
            keyboard_key_event(d, from[i], pressed);
}

void hid_keyboard_report(HidKeyboard *keyboard, Device *d, const uint8_t *report, size_t length)
{
    HidKeyboard now = *keyboard;

    if (keyboard->key_count == 0 || length < (size_t)keyboard->first_key + keyboard->key_count)
        return;
    now.modifiers = report[0];
    memset(now.keys, 0, sizeof now.keys);
    for (int i = 0; i < keyboard->key_count; i++) {
        const uint8_t key = report[keyboard->first_key + i];

        if (key != 0 && key < FIRST_REAL_KEY)
            return;
        /* A key that the report has twice is still pressed only once. */
        if (key >= FIRST_MODIFIER && key <= LAST_MODIFIER)
            now.modifiers |= (uint8_t)(1u << (key - FIRST_MODIFIER));
        else if (!has(now.keys, key))
            now.keys[i] = key;
    }
    send_modifiers(d, keyboard->modifiers & ~now.modifiers, false);
    send_keys(d, keyboard->keys, now.keys, false);
    send_modifiers(d, now.modifiers & ~keyboard->modifiers, true);
    send_keys(d, now.keys, keyboard->keys, true);
    *keyboard = now;
}
