#include "hid-mouse.h"

#include "hid-item.h"

#define PAGE_DESKTOP 0x01
#define PAGE_BUTTON 0x09
#define USAGE(page, number) ((uint32_t)(page) << 16 | (number))
#define USAGE_X USAGE(PAGE_DESKTOP, 0x30)
#define USAGE_Y USAGE(PAGE_DESKTOP, 0x31)
#define USAGE_WHEEL USAGE(PAGE_DESKTOP, 0x38)
#define USAGE_BUTTON_1 USAGE(PAGE_BUTTON, 1)

#define USAGES_MAX 16
#define BITS_MAX 32

/* ---- The layout ---- */

typedef struct {
    uint32_t page, size, count;
    uint32_t bit;                /* where the next field of this report starts */
    uint32_t usages[USAGES_MAX]; /* of the next field; they last for one main item */
    uint32_t usage_count;
    uint32_t usage_min;
} MapState;

static bool complete(const HidMouse *mouse)
{
    return mouse->x.bits && mouse->y.bits;
}

/* What the value number `index` of a field means. */
static uint32_t usage_of(const MapState *state, uint32_t index)
{
    if (state->usage_count == 0)
        return state->usage_min + index;

    const uint32_t last = state->usage_count - 1;

    return state->usages[index < last ? index : last]; /* the last one is for all that remain */
}

static void add_input(MapState *state, uint32_t flags, HidMouse *mouse)
{
    const uint32_t start = state->bit;
    const uint32_t end = hid_field_end(start, state->size, state->count);

    state->bit = end;
    if ((flags & HID_CONSTANT) || !(flags & HID_VARIABLE) || state->size == 0 ||
        state->size > BITS_MAX)
        return;
    if (state->size == 1 && state->count <= BITS_MAX && usage_of(state, 0) == USAGE_BUTTON_1) {
        if (end <= HID_REPORT_BITS_MAX)
            mouse->buttons = (HidField){ (uint16_t)start, (uint8_t)state->count };
        return;
    }
    for (uint32_t i = 0; i < state->count; i++) {
        const uint32_t bit = start + i * state->size;
        const HidField field = { (uint16_t)bit, (uint8_t)state->size };

        if (bit + state->size > HID_REPORT_BITS_MAX)
            return;
        switch (usage_of(state, i)) {
        case USAGE_X:
            if (flags & HID_RELATIVE)
                mouse->x = field;
            break;
        case USAGE_Y:
            if (flags & HID_RELATIVE)
                mouse->y = field;
            break;
        case USAGE_WHEEL: mouse->wheel = field; break;
        }
    }
}

static void end_main_item(MapState *state)
{
    state->usage_count = 0;
    state->usage_min = 0;
}

/* A usage may name its own page, in 4 bytes. */
static uint32_t full_usage(const MapState *state, const HidItem *item)
{
    return item->size == 4 ? item->value : USAGE(state->page, item->value);
}

/* Reads until the end of the first report with movement. False if it can't be understood. */
static bool read_map(HidMouse *mouse, const uint8_t *map, size_t length)
{
    MapState state = { 0 };
    HidItem item;

    for (size_t at = 0; at < length;) {
        if (!hid_read_item(map, length, &at, &item))
            return false;
        switch (item.kind) {
        case HID_USAGE_PAGE: state.page = item.value; break;
        case HID_REPORT_SIZE: state.size = item.value; break;
        case HID_REPORT_COUNT: state.count = item.value; break;
        case HID_USAGE_MIN: state.usage_min = full_usage(&state, &item); break;
        case HID_USAGE:
            if (state.usage_count < USAGES_MAX)
                state.usages[state.usage_count++] = full_usage(&state, &item);
            break;
        case HID_REPORT_ID: /* each report has its own fields, after its number */
            if (complete(mouse))
                return true;
            *mouse = (HidMouse){ .report_id = (uint8_t)item.value };
            state.bit = 8;
            break;
        case HID_INPUT:
            add_input(&state, item.value, mouse);
            end_main_item(&state);
            break;
        case HID_OUTPUT:
        case HID_FEATURE:
        case HID_COLLECTION:
        case HID_END_COLLECTION: end_main_item(&state); break;
        case HID_PUSH:
        case HID_POP: return false;
        }
    }
    return complete(mouse);
}

bool hid_mouse_find_layout(HidMouse *mouse, const uint8_t *map, size_t length)
{
    *mouse = (HidMouse){ 0 };
    if (read_map(mouse, map, length))
        return true;
    *mouse = (HidMouse){ 0 };
    return false;
}

/* ---- The reports ---- */

static uint32_t read_bits(const uint8_t *report, HidField field)
{
    uint32_t value = 0;

    for (unsigned i = 0; i < field.bits; i++) {
        const unsigned bit = field.bit + i;

        value |= (uint32_t)(report[bit / 8] >> bit % 8 & 1) << i;
    }
    return value;
}

static int read_signed(const uint8_t *report, HidField field)
{
    if (field.bits == 0)
        return 0;

    const unsigned unused = BITS_MAX - field.bits;

    return (int32_t)(read_bits(report, field) << unused) >> unused;
}

static bool fits(HidField field, size_t length)
{
    return (size_t)field.bit + field.bits <= length * 8;
}

void hid_mouse_report(HidMouse *mouse, Device *d, const uint8_t *report, size_t length)
{
    if (!complete(mouse) || (mouse->report_id && (length == 0 || report[0] != mouse->report_id)))
        return;
    if (!fits(mouse->buttons, length) || !fits(mouse->x, length) || !fits(mouse->y, length) ||
        !fits(mouse->wheel, length))
        return;

    const int x = read_signed(report, mouse->x), y = read_signed(report, mouse->y);
    const int wheel = read_signed(report, mouse->wheel);
    const uint32_t buttons = read_bits(report, mouse->buttons);
    const uint32_t changed = buttons ^ mouse->held;

    mouse->held = buttons;
    if (x || y)
        mouse_move_event(d, x, y);
    for (unsigned i = 0; i < mouse->buttons.bits; i++)
        if (changed & 1u << i)
            mouse_button_event(d, i + 1, buttons >> i & 1);
    if (wheel)
        mouse_wheel_event(d, wheel);
}
