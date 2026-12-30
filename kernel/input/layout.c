/* Looking up the tables of the layouts. */
#include "layout.h"

#include <string.h>

const KeyLayout *layout_find(const char *setting)
{
    const KeyLayout *layout;

    for (size_t i = 0; (layout = layout_at(i)) != NULL; i++)
        if (strcmp(layout->setting, setting) == 0)
            return layout;
    return NULL;
}

uint16_t layout_compose(uint16_t mark, uint16_t base)
{
    size_t low = 0, high = layout_compose_count;

    while (low < high) {
        size_t middle = low + (high - low) / 2;
        const LayoutCompose *c = &layout_compose_table[middle];

        if (c->mark == mark && c->base == base)
            return c->result;
        if (c->mark < mark || (c->mark == mark && c->base < base))
            low = middle + 1;
        else
            high = middle;
    }
    return 0;
}

uint16_t layout_char(const KeyLayout *layout, uint16_t key, unsigned held, unsigned locks)
{
    if (key >= LAYOUT_KEYS)
        return 0;

    bool shift = held & (LAYOUT_MOD_LSHIFT | LAYOUT_MOD_RSHIFT);
    if (layout->kind[key] == KEY_KEYPAD)
        return layout->chars[key][(locks & LAYOUT_LOCK_NUM) && !shift ? 1 : 0];

    bool altgr = layout->has_altgr && (held & LAYOUT_MOD_RALT);
    bool caps_applies = layout->kind[key] == KEY_ALPHA ||
                        (layout->kind[key] == KEY_SEMIALPHA && !altgr);
    if (caps_applies && (locks & LAYOUT_LOCK_CAPS))
        shift = !shift;
    return layout->chars[key][(altgr ? 2 : 0) + (shift ? 1 : 0)];
}
