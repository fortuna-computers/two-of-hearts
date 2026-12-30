/* The module input: the events of the drivers, the thread that makes messages of them, and the part. */
#include "input/input.h"

#include <stdatomic.h>
#include <string.h>

#include "devices/keyboard.h"
#include "devices/mouse.h"
#include "input/events.h"
#include "input/keyboard.h"
#include "input/mouse.h"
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
static Events mouse_events;
static unsigned mouse_count;
static unsigned mouse_speed = 100; /* a percentage */

static _Atomic(const KeyLayout *) layout;

/* From the drivers, maybe in an interrupt, to the thread. Keyboards and mice have a queue each, so that one
 * doesn't lose what the other sends. */
typedef struct {
    Queue queue;
    bool lost; /* after what is in it, more came */
} EventQueue;
static IrqLock queue_lock; /* covers both, with their memory */

typedef struct {
    Device *keyboard;
    uint16_t key; /* 0: the keyboard went away */
    bool pressed;
} KeyEvent;
#define KEY_EVENTS 64
static KeyEvent key_memory[KEY_EVENTS];
static EventQueue key_queue;

typedef enum { MOUSE_GONE, MOUSE_MOVED, MOUSE_BUTTON, MOUSE_WHEEL } MouseEventKind;
typedef struct {
    Device *mouse;
    MouseEventKind kind;
    union {
        struct {
            int x, y; /* not beyond MOUSE_MOST */
        };
        struct {
            unsigned button;
            bool pressed;
        };
        int steps;
    };
} MouseEvent;
#define MOUSE_EVENTS 64
static MouseEvent mouse_memory[MOUSE_EVENTS];
static EventQueue mouse_queue;

static Thread *thread;
static Typing typing;     /* only the thread's */
static Pointing pointing; /* the same */

const KeyLayout *input_layout(void)
{
    return atomic_load(&layout);
}

/* ---- The events of the drivers ---- */

/* With queue_lock. */
static void add_or_lose(EventQueue *q, const void *event)
{
    if (!queue_add(&q->queue, event))
        q->lost = true;
}

static void add_event(EventQueue *q, const void *event)
{
    irq_lock(&queue_lock);
    add_or_lose(q, event);
    irq_unlock(&queue_lock);
    thread_wake(thread);
}

/* *lost: after all that came before it, some were lost. */
static bool take_event(EventQueue *q, void *event, bool *lost)
{
    irq_lock(&queue_lock);
    bool found = queue_take(&q->queue, event);
    *lost = !found && q->lost;
    if (*lost)
        q->lost = false;
    irq_unlock(&queue_lock);
    return found;
}

static void keyboard_added(Device *d)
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

static void keyboard_removed(Device *d, bool restarting)
{
    (void)restarting;
    lock(&input_lock);
    for (int i = 0; i < KEYBOARDS; i++)
        if (keyboards[i] == d)
            keyboards[i] = NULL;
    keyboard_count--;
    unlock(&input_lock);
    add_event(&key_queue, &(KeyEvent){ .keyboard = d });
}

static void key_event(Device *d, uint16_t key, bool pressed)
{
    if (key != 0)
        add_event(&key_queue, &(KeyEvent){ .keyboard = d, .key = key, .pressed = pressed });
}

static KeyboardEvents keyboard_drivers_events = {
    .common = { "keyboard", keyboard_added, keyboard_removed },
    .key_event = key_event,
};

static void count_mouse(int more)
{
    lock(&input_lock);
    mouse_count += (unsigned)more;
    unlock(&input_lock);
}

static void mouse_added(Device *d)
{
    (void)d;
    count_mouse(1);
}

static void mouse_removed(Device *d, bool restarting)
{
    (void)restarting;
    count_mouse(-1);
    add_event(&mouse_queue, &(MouseEvent){ .mouse = d, .kind = MOUSE_GONE });
}

/* Added to the last event, if the same mouse moved then too: it may move 1,000 times per second. */
static void move_event(Device *d, int x, int y)
{
    const MouseEvent event = { .mouse = d, .kind = MOUSE_MOVED, .x = movement_limit(x), .y = movement_limit(y) };

    irq_lock(&queue_lock);
    MouseEvent *last = queue_last(&mouse_queue.queue);
    bool same = last && last->kind == MOUSE_MOVED && last->mouse == d;
    int sum_x = same ? last->x + event.x : 0, sum_y = same ? last->y + event.y : 0;
    if (same && sum_x == movement_limit(sum_x) && sum_y == movement_limit(sum_y)) {
        last->x = sum_x;
        last->y = sum_y;
    } else {
        add_or_lose(&mouse_queue, &event);
    }
    irq_unlock(&queue_lock);
    thread_wake(thread);
}

static void button_event(Device *d, unsigned button, bool pressed)
{
    add_event(&mouse_queue,
              &(MouseEvent){ .mouse = d, .kind = MOUSE_BUTTON, .button = button, .pressed = pressed });
}

static void wheel_event(Device *d, int steps)
{
    add_event(&mouse_queue, &(MouseEvent){ .mouse = d, .kind = MOUSE_WHEEL, .steps = steps });
}

static MouseEvents mouse_drivers_events = {
    .common = { "mouse", mouse_added, mouse_removed },
    .move_event = move_event,
    .button_event = button_event,
    .wheel_event = wheel_event,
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

static void take_key_events(void)
{
    const unsigned locks = typing.locks;
    KeyEvent event;
    bool lost;

    while (take_event(&key_queue, &event, &lost)) {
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

static void take_mouse_events(void)
{
    MouseEvent event;
    bool lost;

    while (take_event(&mouse_queue, &event, &lost)) {
        lock(&input_lock);
        unsigned speed = mouse_speed;
        unlock(&input_lock);

        switch (event.kind) {
        case MOUSE_GONE: pointing_gone(&pointing, event.mouse); break;
        case MOUSE_MOVED: pointing_moved(&pointing, speed, event.x, event.y); break;
        case MOUSE_BUTTON: pointing_button(&pointing, event.mouse, event.button, event.pressed); break;
        case MOUSE_WHEEL: pointing_wheel(&pointing, event.steps); break;
        }
    }
    if (lost) /* as with the keys */
        pointing_gone(&pointing, NULL);
}

static void run_input(void *arg)
{
    (void)arg;
    for (;;) {
        take_key_events();
        take_mouse_events();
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
      .help = "times that the reader of the keyboard was too slow, and events were lost" },
    { "speed", VALUE_UNSIGNED, &mouse_speed, .writable = true, .min = 10, .max = 1000,
      .help = "of the mouse, as a percentage" },
    { "mice", VALUE_UNSIGNED, &mouse_count, .help = "that are connected" },
    { "mouse_in_use", VALUE_BOOL, &mouse_events.in_use,
      .help = "a program reads /dev/mouse/events" },
    { 0 },
};

static Part part = { .name = "input", .lock = &input_lock, .values = values };

void input_module_init(void)
{
    lock_init(&input_lock);
    irq_lock_init(&queue_lock);
    queue_init(&key_queue.queue, key_memory, sizeof key_memory[0], KEY_EVENTS);
    queue_init(&mouse_queue.queue, mouse_memory, sizeof mouse_memory[0], MOUSE_EVENTS);
    atomic_store(&layout, layout_find(layout_setting));
    events_init(&keyboard_events, "keyboard", message_read_key, &input_lock);
    typing_init(&typing, &keyboard_events);
    events_init(&mouse_events, "mouse", message_read_mouse, &input_lock);
    pointing_init(&pointing, &mouse_events);
    part_register(&part);
    thread = thread_create("input", run_input, NULL, INPUT_STACK_SIZE, PRIORITY_HIGH);
    if (!thread || !resolver_add("keyboard", events_open, &keyboard_events) ||
        !resolver_add("mouse", events_open, &mouse_events))
        kernel_crash("no memory for the module input");
    events_register(&keyboard_drivers_events.common);
    events_register(&mouse_drivers_events.common);
}

MODULE(input_module_init);
