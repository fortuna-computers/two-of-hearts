/* The keyboards, borrowed while kshell is open: which key moved, to what it means. */
#include "devices/keyboard.h"

#include <string.h>

#include "input/input.h"
#include "internal.h"
#include "platform.h"

#define REPEAT_AFTER_US 500000
#define REPEAT_EVERY_US 33333

/* ---- What a key means ---- */

/* The keys that aren't characters, by their names in all layouts. */
static const struct {
    char name[KEY_NAME_SIZE];
    KshellKey key;
} named_keys[] = {
    { "EN", KEY_ENTER }, { "KE", KEY_ENTER }, { "ES", KEY_ESCAPE }, { "BS", KEY_BACKSPACE },
    { "TB", KEY_TAB }, { "DL", KEY_DELETE }, { "HM", KEY_HOME }, { "ED", KEY_END },
    { "PU", KEY_PAGE_UP }, { "PD", KEY_PAGE_DOWN }, { "UP", KEY_UP }, { "DN", KEY_DOWN },
    { "LT", KEY_LEFT }, { "RT", KEY_RIGHT },
};

/* 0 if it is none of them. */
static KshellKey find_named(const char *name)
{
    for (size_t i = 0; i < sizeof named_keys / sizeof named_keys[0]; i++)
        if (strcmp(named_keys[i].name, name) == 0)
            return named_keys[i].key;
    return 0;
}

/* ---- The parser ---- */

/* The LAYOUT_MOD_ bits of the keys that are held. */
static unsigned modifiers(const KeyboardParser *p)
{
    unsigned bits = 0;

    for (unsigned i = 0; i < p->held_count; i++)
        bits |= key_modifier(p->held[i].key);
    return bits;
}

/* 0 if it means nothing. */
static KshellKey translate(KeyboardParser *p, uint16_t key)
{
    const unsigned ctrl = LAYOUT_MOD_LCTRL | LAYOUT_MOD_RCTRL;
    const unsigned other = LAYOUT_MOD_LALT | LAYOUT_MOD_RALT | LAYOUT_MOD_LSUPER | LAYOUT_MOD_RSUPER;
    unsigned held = modifiers(p);
    char name[KEY_NAME_SIZE];

    /* Always asked, since any key ends the wait of a dead one. */
    KshellKey character = key_character(p->layout, &p->dead, key, held, p->locks);
    if (!key_name(p->layout, key, held, p->locks, name))
        return 0;
    KshellKey named = find_named(name);
    if (named != 0)
        return named;
    if ((held & ctrl) && !(held & other) && name[0] >= 'A' && name[0] <= 'Z' && name[1] == '\0')
        return KEY_CTRL(name[0]);
    return character;
}

static void release(KeyboardParser *p, unsigned i)
{
    if (p->repeating && p->held[i].keyboard == p->repeated.keyboard &&
        p->held[i].key == p->repeated.key)
        p->repeating = false;
    p->held[i] = p->held[--p->held_count];
}

void keyboard_parse_start(KeyboardParser *p, const KeyLayout *layout)
{
    *p = (KeyboardParser){ .layout = layout, .locks = LAYOUT_LOCK_NUM };
}

void keyboard_parse_layout(KeyboardParser *p, const KeyLayout *layout)
{
    if (p->layout == layout)
        return;
    p->layout = layout;
    p->dead = (DeadKey){ 0 }; /* it was the old layout's */
}

bool keyboard_parse(KeyboardParser *p, const void *keyboard, uint16_t key, bool pressed,
                    uint64_t now_us, KshellKey *out)
{
    unsigned i = 0;

    while (i < p->held_count && (p->held[i].keyboard != keyboard || p->held[i].key != key))
        i++;
    if (!pressed) {
        if (i < p->held_count)
            release(p, i);
        return false;
    }
    if (i < p->held_count || p->held_count == KEYBOARD_HELD)
        return false;
    p->held[p->held_count++] = (HeldKey){ keyboard, key };

    p->locks ^= key_lock(key) & ~LAYOUT_LOCK_SCROLL; /* that one does nothing here */
    *out = translate(p, key);
    if (*out == 0)
        return false;
    p->repeating = true;
    p->repeated = (HeldKey){ keyboard, key };
    p->repeated_as = *out;
    p->repeat_at_us = now_us + REPEAT_AFTER_US;
    return true;
}

void keyboard_parse_gone(KeyboardParser *p, const void *keyboard)
{
    for (unsigned i = p->held_count; i-- > 0;)
        if (!keyboard || p->held[i].keyboard == keyboard)
            release(p, i);
}

bool keyboard_parse_time(KeyboardParser *p, uint64_t now_us, KshellKey *out)
{
    if (!p->repeating || now_us < p->repeat_at_us)
        return false;
    p->repeat_at_us += REPEAT_EVERY_US;
    if (p->repeat_at_us <= now_us) /* kshell was busy: what was lost isn't made up for */
        p->repeat_at_us = now_us + REPEAT_EVERY_US;
    *out = p->repeated_as;
    return true;
}

/* ---- The devices ---- */

/* The keyboards that have lights to set. More than these work too, without lights. */
#define KEYBOARDS 8
static Lock keyboards_lock;
static Device *keyboards[KEYBOARDS];
static bool lights_wrong; /* a keyboard came, or a lock changed */

/* From the interrupts to kshell's thread. */
typedef struct {
    const Device *keyboard;
    uint16_t key; /* 0: the keyboard is gone */
    bool pressed;
} Event;
#define EVENTS 64
static IrqLock events_lock;
static Event events[EVENTS];
static unsigned first_event, event_count;
static bool events_lost;

static KeyboardParser parser; /* only kshell's thread */

static void add_event(Event event)
{
    irq_lock(&events_lock);
    if (event_count < EVENTS)
        events[(first_event + event_count++) % EVENTS] = event;
    else
        events_lost = true;
    irq_unlock(&events_lock);
}

static bool take_event(Event *event, bool *lost)
{
    irq_lock(&events_lock);
    bool found = event_count > 0;
    if (found) {
        *event = events[first_event];
        first_event = (first_event + 1) % EVENTS;
        event_count--;
    }
    *lost = !found && events_lost; /* after those that came before it */
    if (*lost)
        events_lost = false;
    irq_unlock(&events_lock);
    return found;
}

static void added_event(Device *d)
{
    lock(&keyboards_lock);
    for (int i = 0; i < KEYBOARDS; i++)
        if (!keyboards[i]) {
            keyboards[i] = d;
            break;
        }
    lights_wrong = true;
    unlock(&keyboards_lock);
}

static void removed_event(Device *d, bool restarting)
{
    (void)restarting;
    lock(&keyboards_lock);
    for (int i = 0; i < KEYBOARDS; i++)
        if (keyboards[i] == d)
            keyboards[i] = NULL;
    unlock(&keyboards_lock);
    add_event((Event){ .keyboard = d });
}

static void key_event(Device *d, uint16_t key, bool pressed)
{
    add_event((Event){ .keyboard = d, .key = key, .pressed = pressed });
}

static KeyboardEvents borrower = {
    .common = { "keyboard", added_event, removed_event },
    .key_event = key_event,
};

/* The one at i, held with device_begin so that it stays; NULL if there is none. */
static Device *begin_keyboard(int i)
{
    lock(&keyboards_lock);
    Device *d = keyboards[i];
    if (d && device_begin(d) != OK)
        d = NULL;
    unlock(&keyboards_lock);
    return d;
}

static void set_lights(void)
{
    _Static_assert((int)LAYOUT_LOCK_NUM == LIGHT_NUM_LOCK && (int)LAYOUT_LOCK_CAPS == LIGHT_CAPS_LOCK &&
                   (int)LAYOUT_LOCK_SCROLL == LIGHT_SCROLL_LOCK, "both are USB's");

    lock(&keyboards_lock);
    bool wrong = lights_wrong;
    lights_wrong = false;
    unlock(&keyboards_lock);
    if (!wrong)
        return;
    for (int i = 0; i < KEYBOARDS; i++) {
        Device *d = begin_keyboard(i);

        if (!d)
            continue;
        /* Without lights it works as well, so the answer doesn't matter. */
        keyboard_set_lights(d, parser.locks);
        device_end(d);
    }
}

/* The next key from the events, if one gives any. */
static bool read_events(KshellKey *key)
{
    Event event;
    const unsigned locks = parser.locks;
    bool lost, found = false;

    while (!found && take_event(&event, &lost)) {
        if (event.key == 0) {
            keyboard_parse_gone(&parser, event.keyboard);
            continue;
        }
        keyboard_parse_layout(&parser, input_layout());
        found = keyboard_parse(&parser, event.keyboard, event.key, event.pressed, time_now_us(), key);
    }
    if (!found && lost) /* one may have been a release: better that than a key held for ever */
        keyboard_parse_gone(&parser, NULL);
    if (parser.locks != locks) {
        lock(&keyboards_lock);
        lights_wrong = true;
        unlock(&keyboards_lock);
    }
    return found;
}

bool keyboard_read_key(KshellKey *key)
{
    bool found = read_events(key) || keyboard_parse_time(&parser, time_now_us(), key);

    set_lights();
    return found;
}

void keyboard_init(void)
{
    lock_init(&keyboards_lock);
    irq_lock_init(&events_lock);
}

void keyboard_open(void)
{
    keyboard_parse_start(&parser, input_layout());
    irq_lock(&events_lock);
    event_count = 0;
    events_lost = false;
    irq_unlock(&events_lock);
    devices_borrow(&borrower.common);
}

void keyboard_close(void)
{
    devices_return(&borrower.common);
}
