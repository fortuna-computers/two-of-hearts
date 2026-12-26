/* The keyboards, borrowed while kshell is open: which key moved, to what it means. */
#include "devices/keyboard.h"

#include <string.h>

#include "internal.h"
#include "platform.h"

#define REPEAT_AFTER_US 500000
#define REPEAT_EVERY_US 33333

/* USB's numbers of the keys that need a name here. */
enum {
    USB_A = 4, USB_Z = 29, USB_CAPS_LOCK = 57,
    USB_LEFT_CTRL = 224, USB_LEFT_SHIFT, USB_LEFT_ALT, USB_LEFT_GUI,
    USB_RIGHT_CTRL, USB_RIGHT_SHIFT, USB_RIGHT_ALT, USB_RIGHT_GUI,
};

/* ---- The layout: US ---- */

/* Without and with Shift. The letters aren't here. */
static const KshellKey layout[][2] = {
    [30] = { '1', '!' }, { '2', '@' }, { '3', '#' }, { '4', '$' }, { '5', '%' },
    [35] = { '6', '^' }, { '7', '&' }, { '8', '*' }, { '9', '(' }, { '0', ')' },
    [40] = { KEY_ENTER, KEY_ENTER }, { KEY_ESCAPE, KEY_ESCAPE },
    [42] = { KEY_BACKSPACE, KEY_BACKSPACE }, { KEY_TAB, KEY_TAB }, { ' ', ' ' },
    [45] = { '-', '_' }, { '=', '+' }, { '[', '{' }, { ']', '}' }, { '\\', '|' },
    [50] = { '\\', '|' }, /* the same key on keyboards of other countries */
    [51] = { ';', ':' }, { '\'', '"' }, { '`', '~' }, { ',', '<' }, { '.', '>' }, { '/', '?' },
    [74] = { KEY_HOME, KEY_HOME }, { KEY_PAGE_UP, KEY_PAGE_UP }, { KEY_DELETE, KEY_DELETE },
    [77] = { KEY_END, KEY_END }, { KEY_PAGE_DOWN, KEY_PAGE_DOWN }, { KEY_RIGHT, KEY_RIGHT },
    [80] = { KEY_LEFT, KEY_LEFT }, { KEY_DOWN, KEY_DOWN }, { KEY_UP, KEY_UP },
    /* The numeric pad, as with Num Lock on. */
    [84] = { '/', '/' }, { '*', '*' }, { '-', '-' }, { '+', '+' }, { KEY_ENTER, KEY_ENTER },
    [89] = { '1', '1' }, { '2', '2' }, { '3', '3' }, { '4', '4' }, { '5', '5' },
    [94] = { '6', '6' }, { '7', '7' }, { '8', '8' }, { '9', '9' }, { '0', '0' }, { '.', '.' },
    [100] = { '\\', '|' }, /* beside the left Shift, where there is one */
    [103] = { '=', '=' },
};
#define LAYOUT_KEYS (sizeof layout / sizeof layout[0])

/* ---- The parser ---- */

static bool is_held(const KeyboardParser *p, uint16_t key)
{
    for (unsigned i = 0; i < p->held_count; i++)
        if (p->held[i].key == key)
            return true;
    return false;
}

static bool is_either_held(const KeyboardParser *p, uint16_t left, uint16_t right)
{
    return is_held(p, left) || is_held(p, right);
}

/* 0 if it means nothing. */
static KshellKey translate(const KeyboardParser *p, uint16_t key)
{
    bool shift = is_either_held(p, USB_LEFT_SHIFT, USB_RIGHT_SHIFT);
    bool ctrl = is_either_held(p, USB_LEFT_CTRL, USB_RIGHT_CTRL);
    bool other = is_either_held(p, USB_LEFT_ALT, USB_RIGHT_ALT) ||
                 is_either_held(p, USB_LEFT_GUI, USB_RIGHT_GUI);
    KshellKey found;

    if (key >= USB_A && key <= USB_Z) {
        KshellKey letter = key - USB_A;

        if (other)
            return 0;
        if (ctrl)
            return KEY_CTRL('A') + letter;
        return (shift != p->caps_lock ? 'A' : 'a') + letter;
    }
    found = key < LAYOUT_KEYS ? layout[key][shift] : 0;
    return found < KEY_ENTER && (ctrl || other) ? 0 : found;
}

static void release(KeyboardParser *p, unsigned i)
{
    if (p->repeating && p->held[i].keyboard == p->repeated.keyboard &&
        p->held[i].key == p->repeated.key)
        p->repeating = false;
    p->held[i] = p->held[--p->held_count];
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

    if (key == USB_CAPS_LOCK)
        p->caps_lock = !p->caps_lock;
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
static bool lights_wrong; /* a keyboard came, or Caps Lock changed */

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
    .common = { DEVICE_KEYBOARD, added_event, removed_event },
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
        keyboard_set_lights(d, LIGHT_NUM_LOCK | (parser.caps_lock ? LIGHT_CAPS_LOCK : 0));
        device_end(d);
    }
}

/* The next key from the events, if one gives any. */
static bool read_events(KshellKey *key)
{
    Event event;
    bool lost, caps_lock = parser.caps_lock, found = false;

    while (!found && take_event(&event, &lost)) {
        if (event.key == 0)
            keyboard_parse_gone(&parser, event.keyboard);
        else
            found = keyboard_parse(&parser, event.keyboard, event.key, event.pressed,
                                   time_now_us(), key);
    }
    if (!found && lost) /* one may have been a release: better that than a key held for ever */
        keyboard_parse_gone(&parser, NULL);
    if (parser.caps_lock != caps_lock) {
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
    parser = (KeyboardParser){ 0 };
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
