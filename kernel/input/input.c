/* The module input: the events of the drivers, the thread that makes messages of them, and the part. */
#include "input/input.h"

#include <stdatomic.h>
#include <string.h>

#include "devices/keyboard.h"
#include "input/events.h"
#include "input/keyboard.h"
#include "kernel.h"
#include "module.h"
#include "part.h"
#include "platform.h"
#include "platform_limits.h"
#include "resolver.h"
#include "utilities/queue.h"

/* The keyboards that have lights to set. More than these work too, without lights. */
#define KEYBOARDS 8

/* Covers all below, but for what the interrupts share and the thread's own. */
static Lock input_lock;
static Events keyboard_events;
static Device *keyboards[KEYBOARDS];
static unsigned keyboard_count; /* also those that aren't there */
static bool lights_wrong;       /* a keyboard came, or a lock changed */
static char layout_setting[sizeof((KeyLayout *)0)->setting] = "us";
static unsigned repeat_delay = 500, repeat_rate = 30;

static _Atomic(const KeyLayout *) layout;

/* From the drivers, maybe in an interrupt, to the thread. */
typedef struct {
    Device *keyboard;
    uint16_t key; /* 0: the keyboard went away */
    bool pressed;
} KeyEvent;
#define KEY_EVENTS 64
static IrqLock queue_lock; /* covers these: */
static KeyEvent key_events[KEY_EVENTS];
static Queue key_queue;
static bool queue_lost;

static Thread *thread;
static Typing typing; /* only the thread's */

const KeyLayout *input_layout(void)
{
    return atomic_load(&layout);
}

/* ---- The events of the drivers ---- */

static void add_event(KeyEvent event)
{
    irq_lock(&queue_lock);
    if (!queue_add(&key_queue, &event))
        queue_lost = true;
    irq_unlock(&queue_lock);
    thread_wake(thread);
}

/* *lost: after all that came before it, some were lost. */
static bool take_event(KeyEvent *event, bool *lost)
{
    irq_lock(&queue_lock);
    bool found = queue_take(&key_queue, event);
    *lost = !found && queue_lost;
    if (*lost)
        queue_lost = false;
    irq_unlock(&queue_lock);
    return found;
}

static void added_event(Device *d)
{
    lock(&input_lock);
    for (int i = 0; i < KEYBOARDS; i++)
        if (!keyboards[i]) {
            keyboards[i] = d;
            break;
        }
    keyboard_count++;
    lights_wrong = true;
    unlock(&input_lock);
    thread_wake(thread);
}

static void removed_event(Device *d, bool restarting)
{
    (void)restarting;
    lock(&input_lock);
    for (int i = 0; i < KEYBOARDS; i++)
        if (keyboards[i] == d)
            keyboards[i] = NULL;
    keyboard_count--;
    unlock(&input_lock);
    add_event((KeyEvent){ .keyboard = d });
}

static void key_event(Device *d, uint16_t key, bool pressed)
{
    if (key != 0)
        add_event((KeyEvent){ .keyboard = d, .key = key, .pressed = pressed });
}

static KeyboardEvents drivers_events = {
    .common = { "keyboard", added_event, removed_event },
    .key_event = key_event,
};

/* ---- The lights ---- */

/* The one at i, held with device_begin so that it stays; NULL if there is none. */
static Device *begin_keyboard(int i)
{
    lock(&input_lock);
    Device *d = keyboards[i];
    if (d && device_begin(d) != OK)
        d = NULL;
    unlock(&input_lock);
    return d;
}

static void set_lights(void)
{
    _Static_assert((int)LAYOUT_LOCK_NUM == LIGHT_NUM_LOCK && (int)LAYOUT_LOCK_CAPS == LIGHT_CAPS_LOCK &&
                   (int)LAYOUT_LOCK_SCROLL == LIGHT_SCROLL_LOCK, "both are USB's");

    lock(&input_lock);
    bool wrong = lights_wrong;
    lights_wrong = false;
    unlock(&input_lock);
    for (int i = 0; wrong && i < KEYBOARDS; i++) {
        Device *d = begin_keyboard(i);

        if (!d)
            continue;
        keyboard_set_lights(d, typing.locks); /* without lights it works as well: the answer doesn't matter */
        device_end(d);
    }
}

/* ---- The thread ---- */

static KeySettings settings_now(void)
{
    lock(&input_lock);
    KeySettings s = { .repeat_delay = repeat_delay, .repeat_rate = repeat_rate };
    unlock(&input_lock);
    s.layout = input_layout();
    return s;
}

static void take_events(void)
{
    const unsigned locks = typing.locks;
    KeyEvent event;
    bool lost;

    while (take_event(&event, &lost)) {
        KeySettings s = settings_now();

        if (event.key == 0)
            typing_gone(&typing, &s, event.keyboard);
        else
            typing_moved(&typing, &s, event.keyboard, event.key, event.pressed, time_now_us());
    }
    if (lost) { /* one may have been a release: better that than a key held for ever */
        KeySettings s = settings_now();
        typing_gone(&typing, &s, NULL);
    }
    if (typing.locks != locks) {
        lock(&input_lock);
        lights_wrong = true;
        unlock(&input_lock);
    }
}

static void run_input(void *arg)
{
    (void)arg;
    for (;;) {
        take_events();
        set_lights();
        KeySettings s = settings_now();
        typing_repeat(&typing, &s, time_now_us());
        thread_sleep(typing_wait_ms(&typing, time_now_us()));
    }
}

/* ---- The part ---- */

static Error change_layout(const ValueData *data)
{
    const KeyLayout *found = layout_find(data->text);

    if (!found)
        return ERROR_BAD_REQUEST;
    lock(&input_lock);
    memcpy(layout_setting, found->setting, sizeof layout_setting);
    atomic_store(&layout, found);
    unlock(&input_lock);
    return OK;
}

static const Value values[] = {
    { "layout", VALUE_TEXT, layout_setting, .change = change_layout,
      .help = "us, us-intl, br, gb, de, fr, es, it or pt" },
    { "repeat_delay", VALUE_UNSIGNED, &repeat_delay, .writable = true, .min = 100, .max = 2000,
      .help = "ms that a key is held before it repeats" },
    { "repeat_rate", VALUE_UNSIGNED, &repeat_rate, .writable = true, .max = 60,
      .help = "repeats per second; 0: none" },
    { "keyboards", VALUE_UNSIGNED, &keyboard_count, .help = "that are connected" },
    { "keyboard_in_use", VALUE_BOOL, &keyboard_events.in_use,
      .help = "a program reads /dev/keyboard/events" },
    { "lost", VALUE_UNSIGNED, &keyboard_events.losses,
      .help = "times that the reader was too slow, and events were lost" },
    { 0 },
};

static Part part = { .name = "input", .lock = &input_lock, .values = values };

void input_module_init(void)
{
    lock_init(&input_lock);
    irq_lock_init(&queue_lock);
    queue_init(&key_queue, key_events, sizeof key_events[0], KEY_EVENTS);
    atomic_store(&layout, layout_find(layout_setting));
    events_init(&keyboard_events, "keyboard", &input_lock);
    typing_init(&typing, &keyboard_events);
    part_register(&part);
    thread = thread_create("input", run_input, NULL, INPUT_STACK_SIZE, PRIORITY_HIGH);
    if (!thread || !resolver_add("keyboard", events_open, &keyboard_events))
        kernel_crash("no memory for the module input");
    events_register(&drivers_events.common);
}

MODULE(input_module_init);
