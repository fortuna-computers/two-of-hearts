/* Keyboard layouts: the character of each key, with Shift, with the right Alt and with both. From
 * the Fortuna Graphics Card. Full description: doc/internals/input.md
 *
 * A dead key's character is the combining mark of its accent (U+0301 for the acute one), which no
 * other key gives. What it makes of the next character is in one table, for all layouts. */
#ifndef INPUT_LAYOUT_H
#define INPUT_LAYOUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LAYOUT_KEYS 0x88 /* USB's numbers 0 to 0x87, which is the key / of ABNT2 */

/* What Caps Lock and Num Lock do to a key. */
typedef enum {
    KEY_PLAIN,     /* nothing */
    KEY_ALPHA,     /* Caps Lock acts as Shift */
    KEY_SEMIALPHA, /* the same, but not with the right Alt */
    KEY_KEYPAD,    /* the second character with Num Lock on and without Shift, or else the first */
} KeyKind;

/* The texts are inside, without pointers, so that all of it is constant data. */
typedef struct {
    char setting[8];                /* "us-intl" */
    char name[20];                  /* "US International" */
    bool has_altgr;                 /* false: the right Alt is only another Alt */
    uint16_t chars[LAYOUT_KEYS][4]; /* alone, Shift, right Alt, both; 0: no character */
    uint8_t kind[LAYOUT_KEYS];      /* KeyKind */
} KeyLayout;

/* What is held: one bit for each of the keys 224 to 231. */
enum {
    LAYOUT_MOD_LCTRL = 1 << 0,
    LAYOUT_MOD_LSHIFT = 1 << 1,
    LAYOUT_MOD_LALT = 1 << 2,
    LAYOUT_MOD_LSUPER = 1 << 3,
    LAYOUT_MOD_RCTRL = 1 << 4,
    LAYOUT_MOD_RSHIFT = 1 << 5,
    LAYOUT_MOD_RALT = 1 << 6,
    LAYOUT_MOD_RSUPER = 1 << 7,
};

/* The locks that are on, as USB sends them to a keyboard's lights. */
enum {
    LAYOUT_LOCK_NUM = 1 << 0,
    LAYOUT_LOCK_CAPS = 1 << 1,
    LAYOUT_LOCK_SCROLL = 1 << 2,
};

/* A dead key and the next character. */
typedef struct {
    uint16_t mark, base, result;
} LayoutCompose;

/* Sorted by mark, then by base. */
extern const LayoutCompose layout_compose_table[];
extern const size_t layout_compose_count;

/* The layouts one by one, from 0; US is the first. NULL: there are no more. */
const KeyLayout *layout_at(size_t index);

/* By its setting, such as "us-intl". NULL: none. */
const KeyLayout *layout_find(const char *setting);

/* Is it what a dead key gives? */
static inline bool layout_is_dead(uint16_t character)
{
    return character >= 0x0300 && character <= 0x036f;
}

/* What a dead key makes of a character, or 0 if nothing. `base` may be a mark too. */
uint16_t layout_compose(uint16_t mark, uint16_t base);

/* The key's character, or 0. It may be a dead key's. Ctrl, Alt and the Windows key change nothing. */
uint16_t layout_char(const KeyLayout *layout, uint16_t key, unsigned held, unsigned locks);

#endif
