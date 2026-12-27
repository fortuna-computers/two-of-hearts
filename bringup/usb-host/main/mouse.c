#include "mouse.h"

#define PAGE_DESKTOP 0x01
#define PAGE_BUTTON 0x09
#define USAGE(page, number) ((uint32_t)(page) << 16 | (number))
#define USAGE_X USAGE(PAGE_DESKTOP, 0x30)
#define USAGE_Y USAGE(PAGE_DESKTOP, 0x31)
#define USAGE_WHEEL USAGE(PAGE_DESKTOP, 0x38)
#define USAGE_BUTTON_1 USAGE(PAGE_BUTTON, 1)

// Items of a description, without the two bits of their size.
#define ITEM_INPUT 0x80
#define ITEM_COLLECTION 0xA0
#define ITEM_FEATURE 0xB0
#define ITEM_OUTPUT 0x90
#define ITEM_END_COLLECTION 0xC0
#define ITEM_USAGE_PAGE 0x04
#define ITEM_REPORT_SIZE 0x74
#define ITEM_REPORT_ID 0x84
#define ITEM_REPORT_COUNT 0x94
#define ITEM_PUSH 0xA4
#define ITEM_POP 0xB4
#define ITEM_USAGE 0x08
#define ITEM_USAGE_MIN 0x18
#define ITEM_LONG 0xFE

#define INPUT_CONSTANT 0x01
#define INPUT_VARIABLE 0x02

#define MAX_USAGES 16
#define MAX_BITS 32

typedef struct {
    uint32_t page, size, count;
    uint32_t bit;                               // where the next field of this report starts
    uint32_t usages[MAX_USAGES];                // of the next field; they last for one main item
    int usage_count;
    uint32_t usage_min;
} map_state_t;

static bool complete(const mouse_layout_t *layout)
{
    return layout->x.bits && layout->y.bits;
}

// What the value number `index` of a field means.
static uint32_t usage_of(const map_state_t *state, uint32_t index)
{
    if (state->usage_count == 0)
        return state->usage_min + index;
    const uint32_t last = state->usage_count - 1;
    return state->usages[index < last ? index : last];      // the last one is for all that remain
}

static void add_input(map_state_t *state, uint32_t flags, mouse_layout_t *layout)
{
    const uint32_t start = state->bit;
    state->bit += state->size * state->count;
    if ((flags & INPUT_CONSTANT) || !(flags & INPUT_VARIABLE) || state->size == 0 ||
        state->size > MAX_BITS)
        return;
    if (state->size == 1 && state->count <= MAX_BITS && usage_of(state, 0) == USAGE_BUTTON_1) {
        layout->buttons = (mouse_field_t){start, state->count};
        return;
    }
    for (uint32_t i = 0; i < state->count; i++) {
        const mouse_field_t field = {start + i * state->size, state->size};
        switch (usage_of(state, i)) {
        case USAGE_X: layout->x = field; break;
        case USAGE_Y: layout->y = field; break;
        case USAGE_WHEEL: layout->wheel = field; break;
        }
    }
}

static void end_main_item(map_state_t *state)
{
    state->usage_count = 0;
    state->usage_min = 0;
}

// A usage may name its own page, in 4 bytes.
static uint32_t full_usage(const map_state_t *state, uint32_t value, size_t size)
{
    return size == 4 ? value : USAGE(state->page, value);
}

bool mouse_find_layout(const uint8_t *map, size_t length, mouse_layout_t *layout)
{
    map_state_t state = {0};
    size_t at = 0;
    *layout = (mouse_layout_t){0};
    while (at < length) {
        const uint8_t head = map[at];
        const size_t size = (head & 3) == 3 ? 4 : head & 3;
        if (head == ITEM_LONG || at + 1 + size > length)
            return false;
        uint32_t value = 0;
        for (size_t i = 0; i < size; i++)
            value |= (uint32_t)map[at + 1 + i] << (8 * i);
        at += 1 + size;

        switch (head & 0xFC) {
        case ITEM_USAGE_PAGE: state.page = value; break;
        case ITEM_REPORT_SIZE: state.size = value; break;
        case ITEM_REPORT_COUNT: state.count = value; break;
        case ITEM_USAGE_MIN: state.usage_min = full_usage(&state, value, size); break;
        case ITEM_USAGE:
            if (state.usage_count < MAX_USAGES)
                state.usages[state.usage_count++] = full_usage(&state, value, size);
            break;
        case ITEM_REPORT_ID:                    // each report has its own fields, after its number
            if (complete(layout))
                return true;
            *layout = (mouse_layout_t){.report_id = value};
            state.bit = 8;
            break;
        case ITEM_INPUT:
            add_input(&state, value, layout);
            end_main_item(&state);
            break;
        case ITEM_OUTPUT:
        case ITEM_FEATURE:
        case ITEM_COLLECTION:
        case ITEM_END_COLLECTION:
            end_main_item(&state);
            break;
        case ITEM_PUSH:
        case ITEM_POP:
            return false;
        }
    }
    return complete(layout);
}

static uint32_t read_bits(const uint8_t *report, mouse_field_t field)
{
    uint32_t value = 0;
    for (int i = 0; i < field.bits; i++) {
        const int bit = field.bit + i;
        value |= (uint32_t)(report[bit / 8] >> (bit % 8) & 1) << i;
    }
    return value;
}

static int read_signed(const uint8_t *report, mouse_field_t field)
{
    if (field.bits == 0)
        return 0;
    const int unused = MAX_BITS - field.bits;
    return (int32_t)(read_bits(report, field) << unused) >> unused;
}

static bool fits(mouse_field_t field, size_t length)
{
    return field.bit + field.bits <= length * 8;
}

bool mouse_read(const mouse_layout_t *layout, const uint8_t *report, size_t length,
                mouse_report_t *values)
{
    if (layout->report_id && (length == 0 || report[0] != layout->report_id))
        return false;
    if (!fits(layout->buttons, length) || !fits(layout->x, length) || !fits(layout->y, length) ||
        !fits(layout->wheel, length))
        return false;
    *values = (mouse_report_t){
        .buttons = read_bits(report, layout->buttons),
        .x = read_signed(report, layout->x),
        .y = read_signed(report, layout->y),
        .wheel = read_signed(report, layout->wheel),
    };
    return true;
}
