#include "keys.h"

#include <string.h>

#define PAGE_KEYBOARD 0x07
#define FIRST_MODIFIER 0xE0
#define FIRST_REAL_KEY 0x04                     // below it are error codes

// Items of a report map, without the two bits of their size.
#define ITEM_INPUT 0x80
#define ITEM_USAGE_PAGE 0x04
#define ITEM_REPORT_SIZE 0x74
#define ITEM_REPORT_ID 0x84
#define ITEM_REPORT_COUNT 0x94
#define ITEM_USAGE_MIN 0x18
#define ITEM_LONG 0xFE

#define INPUT_CONSTANT 0x01
#define INPUT_VARIABLE 0x02

typedef struct {
    uint32_t page, size, count, id, usage_min;
    uint32_t bit;                               // where the next field of this report starts
    bool modifiers;                             // seen in this report, in its first byte
} map_state_t;

// True when the field completes the usual layout.
static bool add_input(map_state_t *state, uint32_t flags, keys_layout_t *layout)
{
    const uint32_t start = state->bit;
    state->bit += state->size * state->count;
    if (state->page != PAGE_KEYBOARD || (flags & INPUT_CONSTANT))
        return false;
    if (flags & INPUT_VARIABLE) {
        state->modifiers |= start == 0 && state->size == 1 && state->count == 8 &&
                            state->usage_min == FIRST_MODIFIER;
        return false;
    }
    if (!state->modifiers || state->size != 8 || (start != 8 && start != 16) ||
        state->count == 0 || state->count > KEYS_MAX)
        return false;
    *layout = (keys_layout_t){state->id, start / 8, state->count};
    return true;
}

bool keys_find_layout(const uint8_t *map, size_t length, keys_layout_t *layout)
{
    map_state_t state = {0};
    size_t at = 0;
    while (at < length) {
        const uint8_t head = map[at];
        if (head == ITEM_LONG)                  // no keyboard uses them
            return false;
        const size_t size = (head & 3) == 3 ? 4 : head & 3;
        if (at + 1 + size > length)
            return false;
        uint32_t value = 0;
        for (size_t i = 0; i < size; i++)
            value |= (uint32_t)map[at + 1 + i] << (8 * i);
        at += 1 + size;

        switch (head & 0xFC) {
        case ITEM_USAGE_PAGE: state.page = value; break;
        case ITEM_REPORT_SIZE: state.size = value; break;
        case ITEM_REPORT_COUNT: state.count = value; break;
        case ITEM_USAGE_MIN: state.usage_min = value; break;
        case ITEM_REPORT_ID:                    // each report has its own fields
            state.id = value;
            state.bit = 0;
            state.modifiers = false;
            break;
        case ITEM_INPUT:
            if (add_input(&state, value, layout))
                return true;
            break;
        }
    }
    return false;
}

static bool has(const uint8_t keys[KEYS_MAX], uint8_t key)
{
    return memchr(keys, key, KEYS_MAX) != NULL;
}

// Adds the keys that are in `from` and not in `other`.
static int add_changes(const uint8_t from[KEYS_MAX], const uint8_t other[KEYS_MAX], bool pressed,
                       keys_change_t *changes)
{
    int count = 0;
    for (int i = 0; i < KEYS_MAX; i++)
        if (from[i] != 0 && !has(other, from[i]))
            changes[count++] = (keys_change_t){from[i], pressed};
    return count;
}

static int add_modifiers(uint8_t bits, bool pressed, keys_change_t *changes)
{
    int count = 0;
    for (int i = 0; i < 8; i++)
        if (bits & (1 << i))
            changes[count++] = (keys_change_t){FIRST_MODIFIER + i, pressed};
    return count;
}

int keys_read(const keys_layout_t *layout, const uint8_t *report, size_t length,
              keys_state_t *state, keys_change_t changes[KEYS_MAX_CHANGES])
{
    if (length < (size_t)layout->first_key + layout->key_count)
        return -1;
    keys_state_t now = {.modifiers = report[0]};
    for (int i = 0; i < layout->key_count; i++) {
        const uint8_t key = report[layout->first_key + i];
        if (key != 0 && key < FIRST_REAL_KEY)
            return -1;
        now.keys[i] = key;
    }
    int count = add_modifiers(state->modifiers & ~now.modifiers, false, changes);
    count += add_changes(state->keys, now.keys, false, changes + count);
    count += add_modifiers(now.modifiers & ~state->modifiers, true, changes + count);
    count += add_changes(now.keys, state->keys, true, changes + count);
    *state = now;
    return count;
}
