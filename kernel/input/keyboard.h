/* The keys of all keyboards together, from their numbers to the messages of /dev/keyboard/events: what
 * is held, the locks, dead keys and repeats. No lock: only one thread uses it. The time is always an
 * argument. Full description: doc/internals/input.md */
#ifndef INPUT_KEYBOARD_H
#define INPUT_KEYBOARD_H

#include <stdbool.h>
#include <stdint.h>

#include "input/events.h"

/* What the user chose. */
typedef struct {
    const KeyLayout *layout;
    unsigned repeat_delay; /* ms until the first repeat */
    unsigned repeat_rate;  /* per second; 0: none */
} KeySettings;

typedef struct {
    const void *keyboard;
    uint16_t key;
    unsigned round; /* what events_press returned */
    EventsKey is;   /* its name and character when it was pressed */
} KeyHeld;

typedef struct {
    Events *to;
    unsigned locks; /* LAYOUT_LOCK_ bits, those that are on */
    KeyHeld held[EVENTS_DEVICES]; /* from the oldest */
    unsigned held_count;
    DeadKey dead;
    const KeyLayout *dead_layout; /* of which it is */
    bool repeating;
    KeyHeld repeated; /* also in held */
    uint64_t repeat_at_us;
} Typing;

/* Num Lock is on. */
void typing_init(Typing *typing, Events *to);

/* keyboard is only compared, and never NULL. */
void typing_moved(Typing *typing, const KeySettings *settings, const void *keyboard, uint16_t key, bool pressed,
                uint64_t now_us);

/* All that this keyboard holds is released. NULL: all that any does. */
void typing_gone(Typing *typing, const KeySettings *settings, const void *keyboard);

/* Sends the repeat whose time has come, if any. */
void typing_repeat(Typing *typing, const KeySettings *settings, uint64_t now_us);

/* Until typing_repeat has something to do, or FOREVER. */
uint32_t typing_wait_ms(const Typing *typing, uint64_t now_us);

#endif
