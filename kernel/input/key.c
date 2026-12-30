/* The names of the keys, and their characters, with dead keys. */
#include "key.h"

#include <string.h>

#include "utilities/utf8.h"

/* USB's numbers of the keys that need a name here. */
enum {
    USB_CAPS_LOCK = 57, USB_SCROLL_LOCK = 71, USB_NUM_LOCK = 83,
    USB_PAD_1 = 89, USB_PAD_POINT = 99,
    USB_LEFT_CTRL = 224, USB_RIGHT_GUI = 231,
};

/* The keys whose name is the same in all layouts. */
static const char fixed_names[][KEY_NAME_SIZE] = {
    [40] = "EN", "ES", "BS", "TB", "SP",
    [USB_CAPS_LOCK] = "CL",
    [58] = "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12",
    [70] = "PS", "SL", "PB", "IN", "HM", "PU", "DL", "ED", "PD", "RT", "LT", "DN", "UP", "NL",
    [84] = "KD", "KX", "KM", "KP", "KE",
    [USB_PAD_1] = "K1", "K2", "K3", "K4", "K5", "K6", "K7", "K8", "K9", "K0", "K.",
    [101] = "MN",
    [103] = "K=", "F13", "F14", "F15", "F16", "F17", "F18", "F19", "F20", "F21", "F22", "F23", "F24",
    [133] = "K,",
    [USB_LEFT_CTRL] = "LC", "LS", "LA", "LW", "RC", "RS", "RA", "RW",
};
#define FIXED_NAMES (sizeof fixed_names / sizeof fixed_names[0])

/* The number pad while it doesn't give digits. */
static const char pad_names[][KEY_NAME_SIZE] = {
    "ED", "DN", "PD", "LT", "K5", "RT", "HM", "UP", "PU", "IN", "DL",
};
_Static_assert(sizeof pad_names / sizeof pad_names[0] == USB_PAD_POINT - USB_PAD_1 + 1,
               "one for each key");

static uint32_t capital(uint32_t character)
{
    bool small = (character >= 'a' && character <= 'z') ||
                 (character >= 0xe0 && character <= 0xfe && character != 0xf7); /* the ÷ */

    return small ? character - 0x20 : character;
}

static bool pad_gives_digits(unsigned held, unsigned locks)
{
    return (locks & LAYOUT_LOCK_NUM) && !(held & (LAYOUT_MOD_LSHIFT | LAYOUT_MOD_RSHIFT));
}

bool key_name(const KeyLayout *layout, uint16_t key, unsigned held, unsigned locks,
              char name[KEY_NAME_SIZE])
{
    if (key >= USB_PAD_1 && key <= USB_PAD_POINT && !pad_gives_digits(held, locks)) {
        strcpy(name, pad_names[key - USB_PAD_1]);
        return true;
    }
    if (key < FIXED_NAMES && fixed_names[key][0] != '\0') {
        strcpy(name, fixed_names[key]);
        return true;
    }

    uint32_t printed = layout_char(layout, key, 0, 0);
    if (printed == 0)
        return false;
    if (layout_is_dead(printed)) {
        printed = layout_compose(printed, ' ');
        if (printed == 0)
            printed = '?';
    }
    name[utf8_encode(capital(printed), name)] = '\0';
    return true;
}

bool key_is_fixed_name(const char *name)
{
    /* Those of pad_names are here too. */
    for (size_t i = 0; i < FIXED_NAMES; i++)
        if (fixed_names[i][0] != '\0' && strcmp(fixed_names[i], name) == 0)
            return true;
    return false;
}

unsigned key_modifier(uint16_t key)
{
    return key >= USB_LEFT_CTRL && key <= USB_RIGHT_GUI ? 1u << (key - USB_LEFT_CTRL) : 0;
}

unsigned key_lock(uint16_t key)
{
    return key == USB_NUM_LOCK      ? LAYOUT_LOCK_NUM
           : key == USB_CAPS_LOCK   ? LAYOUT_LOCK_CAPS
           : key == USB_SCROLL_LOCK ? LAYOUT_LOCK_SCROLL
                                    : 0;
}

/* Is a key held with which no other types anything? */
static bool is_shortcut(const KeyLayout *layout, unsigned held)
{
    unsigned keys = LAYOUT_MOD_LCTRL | LAYOUT_MOD_RCTRL | LAYOUT_MOD_LALT | LAYOUT_MOD_LSUPER |
                    LAYOUT_MOD_RSUPER;

    if (!layout->has_altgr)
        keys |= LAYOUT_MOD_RALT;
    return held & keys;
}

uint32_t key_character(const KeyLayout *layout, DeadKey *dead, uint16_t key, unsigned held,
                       unsigned locks)
{
    if (key_modifier(key) || key_lock(key))
        return 0;

    uint16_t waiting = dead->waiting;
    dead->waiting = 0;
    if (is_shortcut(layout, held))
        return 0;

    uint16_t character = layout_char(layout, key, held, locks);
    uint16_t composed = waiting != 0 ? layout_compose(waiting, character) : 0;
    if (composed != 0)
        return composed;
    if (layout_is_dead(character)) {
        dead->waiting = character;
        return 0;
    }
    /* Enter, Backspace and such: their name says it all. */
    return character < ' ' || character == 0x7f ? 0 : character;
}
