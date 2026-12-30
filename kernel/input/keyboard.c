#include "input/keyboard.h"

#include <string.h>

#define SECOND_US 1000000u

/* The LAYOUT_MOD_ bits of the keys that are held. */
static unsigned modifiers(const Typing *k)
{
    unsigned bits = 0;

    for (unsigned i = 0; i < k->held_count; i++)
        bits |= key_modifier(k->held[i].key);
    return bits;
}

static uint8_t held_after(const Typing *k, const KeyLayout *layout)
{
    unsigned bits = modifiers(k), alt = LAYOUT_MOD_LALT;
    uint8_t held = 0;

    if (!layout->has_altgr) /* or else the right one is for third characters */
        alt |= LAYOUT_MOD_RALT;
    if (bits & (LAYOUT_MOD_LSHIFT | LAYOUT_MOD_RSHIFT))
        held |= HELD_SHIFT;
    if (bits & (LAYOUT_MOD_LCTRL | LAYOUT_MOD_RCTRL))
        held |= HELD_CTRL;
    if (bits & alt)
        held |= HELD_ALT;
    if (bits & (LAYOUT_MOD_LSUPER | LAYOUT_MOD_RSUPER))
        held |= HELD_WINDOWS;
    return held;
}

static Message message_of(const Typing *k, const KeyLayout *layout, const EventsKey *key, char sign)
{
    Message m = { .sign = sign, .held = held_after(k, layout), .character = key->character };

    memcpy(m.name, key->name, sizeof m.name);
    return m;
}

/* Its place in held, or held_count. */
static unsigned find(const Typing *k, const void *keyboard, uint16_t key)
{
    unsigned i = 0;

    while (i < k->held_count && (k->held[i].keyboard != keyboard || k->held[i].key != key))
        i++;
    return i;
}

/* ---- Pressing and releasing ---- */

static bool is_dead(const Typing *k, const KeyLayout *layout, uint16_t key)
{
    return layout_is_dead(layout_char(layout, key, modifiers(k), k->locks));
}

static void start_repeating(Typing *k, const KeySettings *s, const KeyHeld *held, uint64_t now_us)
{
    k->repeating = s->repeat_rate > 0 && held->round != 0 && !key_modifier(held->key) &&
                   !key_lock(held->key) && !is_dead(k, s->layout, held->key);
    k->repeated = *held;
    k->repeat_at_us = now_us + s->repeat_delay * UINT64_C(1000);
}

static void press(Typing *k, const KeySettings *s, const void *keyboard, uint16_t key, uint64_t now_us)
{
    KeyHeld *held = &k->held[k->held_count];

    if (k->held_count == EVENTS_DEVICES)
        return;
    *held = (KeyHeld){ .keyboard = keyboard, .key = key };
    k->held_count++; /* before the name: it says what is held after it */
    unsigned bits = modifiers(k);
    if (!key_name(s->layout, key, bits, k->locks, held->is.name)) {
        k->held_count--;
        return;
    }
    k->locks ^= key_lock(key);
    if (k->dead_layout != s->layout) {
        k->dead = (DeadKey){ 0 };
        k->dead_layout = s->layout;
    }
    held->is.character = key_character(s->layout, &k->dead, key, bits, k->locks);

    Message m = message_of(k, s->layout, &held->is, '+');
    held->round = events_press(k->to, &m);
    start_repeating(k, s, held, now_us);
}

static void release(Typing *k, const KeyLayout *layout, unsigned i)
{
    KeyHeld was = k->held[i];

    k->held_count--;
    memmove(&k->held[i], &k->held[i + 1], (k->held_count - i) * sizeof k->held[0]);
    if (key_modifier(was.key) || (was.keyboard == k->repeated.keyboard && was.key == k->repeated.key))
        k->repeating = false;
    Message m = message_of(k, layout, &was.is, '-');
    events_release(k->to, &m, was.round);
}

void typing_moved(Typing *k, const KeySettings *s, const void *keyboard, uint16_t key, bool pressed,
                uint64_t now_us)
{
    unsigned i = find(k, keyboard, key);
    bool is_held = i < k->held_count;

    if (pressed && !is_held)
        press(k, s, keyboard, key, now_us);
    else if (!pressed && is_held)
        release(k, s->layout, i);
}

void typing_gone(Typing *k, const KeySettings *s, const void *keyboard)
{
    for (unsigned i = k->held_count; i-- > 0;)
        if (!keyboard || k->held[i].keyboard == keyboard)
            release(k, s->layout, i);
}

/* ---- Repeats ---- */

void typing_repeat(Typing *k, const KeySettings *s, uint64_t now_us)
{
    if (!k->repeating || now_us < k->repeat_at_us)
        return;
    Message m = message_of(k, s->layout, &k->repeated.is, '*');
    if (s->repeat_rate == 0 || !events_repeat(k->to, &m, k->repeated.round)) {
        k->repeating = false;
        return;
    }
    uint64_t every_us = SECOND_US / s->repeat_rate;
    k->repeat_at_us += every_us;
    if (k->repeat_at_us <= now_us) /* those that are late aren't made up for */
        k->repeat_at_us = now_us + every_us;
}

uint32_t typing_wait_ms(const Typing *k, uint64_t now_us)
{
    if (!k->repeating)
        return FOREVER;
    return k->repeat_at_us <= now_us ? 0 : (uint32_t)((k->repeat_at_us - now_us + 999) / 1000);
}

void typing_init(Typing *k, Events *to)
{
    *k = (Typing){ .to = to, .locks = LAYOUT_LOCK_NUM };
}
