/* From a key's number, as the drivers send it, to its name and character. It keeps nothing but
 * what the caller gives it. Full description: doc/internals/input.md */
#ifndef INPUT_KEY_H
#define INPUT_KEY_H

#include <stdbool.h>
#include <stdint.h>

#include "input/layout.h"

#define KEY_NAME_SIZE 5 /* with the zero */

/* In all of these, `held` has LAYOUT_MOD_ bits, and `locks` LAYOUT_LOCK_ ones. */

/* The key's name, such as "A", "DL" or "K5". False: a key without a name, to be ignored. */
bool key_name(const KeyLayout *layout, uint16_t key, unsigned held, unsigned locks,
              char name[KEY_NAME_SIZE]);

/* Is it one of those that aren't what is printed on the key, such as "DL"? */
bool key_is_fixed_name(const char *name);

/* The LAYOUT_MOD_ bit of the keys 224 to 231, and 0 of any other. */
unsigned key_modifier(uint16_t key);

/* The LAYOUT_LOCK_ bit of the key that turns that lock on and off, and 0 of any other. */
unsigned key_lock(uint16_t key);

/* A dead key waits here for the next one. All zeros at the start and after a change of layout. */
typedef struct {
    uint16_t waiting;
} DeadKey;

/* The character of a press, or 0. */
uint32_t key_character(const KeyLayout *layout, DeadKey *dead, uint16_t key, unsigned held,
                       unsigned locks);

#endif
