/* The emulator's window, with events put in SDL's queue. TEST_CASE says which test;
 * test/pc/window.sh and crashes.sh run them, with --window. */
#include <SDL3/SDL.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <unistd.h>

#include "input-events.h"
#include "devices/graphics.h"
#include "kernel.h"
#include "pc.h"

static void push(SDL_Event e)
{
    CHECK(SDL_PushEvent(&e));
}

static void push_key(SDL_Scancode key, SDL_Keymod modifiers, bool down, bool repeat)
{
    push((SDL_Event){ .key = { .type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP,
                               .scancode = key, .mod = modifiers, .down = down,
                               .repeat = repeat } });
}

static void push_button(uint8_t button, bool down)
{
    push((SDL_Event){ .button = { .type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN
                                               : SDL_EVENT_MOUSE_BUTTON_UP,
                                  .button = button, .down = down } });
}

static void push_motion(float x, float y)
{
    push((SDL_Event){ .motion = { .type = SDL_EVENT_MOUSE_MOTION, .xrel = x, .yrel = y } });
}

static void push_wheel(float y, SDL_MouseWheelDirection direction)
{
    push((SDL_Event){ .wheel = { .type = SDL_EVENT_MOUSE_WHEEL, .y = y,
                                 .direction = direction } });
}

static void push_window(SDL_EventType type)
{
    push((SDL_Event){ .window = { .type = type } });
}

/* ---- In the window's thread, where SDL's calls belong ---- */

static struct {
    int x, y, width, height;
    char title[64];
} seen;

static void look(void *arg)
{
    SDL_Window **windows = SDL_GetWindows(NULL);

    (void)arg;
    CHECK(windows && windows[0]);
    SDL_GetWindowPosition(windows[0], &seen.x, &seen.y);
    SDL_GetWindowSize(windows[0], &seen.width, &seen.height);
    snprintf(seen.title, sizeof seen.title, "%s", SDL_GetWindowTitle(windows[0]));
    SDL_free(windows);
}

static void change_place(void *arg)
{
    SDL_Window **windows = SDL_GetWindows(NULL);

    (void)arg;
    SDL_SetWindowPosition(windows[0], 30, 40);
    SDL_SetWindowSize(windows[0], 700, 500);
    SDL_free(windows);
}

/* Long enough for the window to have handled what was pushed, and drawn some frames. */
static void settle(void)
{
    thread_sleep(200);
}

/* ---- The tests ---- */

static void test_keyboard(void)
{
    push_key(SDL_SCANCODE_A, 0, true, false);
    push_key(SDL_SCANCODE_A, 0, true, true);
    push_key(SDL_SCANCODE_A, 0, false, false);
    push_key(SDL_SCANCODE_MEDIA_PLAY, 0, true, false); /* above USB's */
    settle();
    CHECK_EVENTS("key 4 down\nkey 4 up\n");

    /* The window's own keys. */
    push_key(SDL_SCANCODE_F11, SDL_KMOD_LCTRL | SDL_KMOD_LSHIFT, true, false);
    push_key(SDL_SCANCODE_F11, SDL_KMOD_LCTRL | SDL_KMOD_LSHIFT, false, false);
    push_key(SDL_SCANCODE_G, SDL_KMOD_LCTRL | SDL_KMOD_LALT, true, false);
    push_key(SDL_SCANCODE_G, SDL_KMOD_LCTRL | SDL_KMOD_LALT, false, false);
    push_key(SDL_SCANCODE_F12, SDL_KMOD_LCTRL | SDL_KMOD_LSHIFT, true, false);
    push_key(SDL_SCANCODE_F12, 0, false, false);
    push_key(SDL_SCANCODE_F11, SDL_KMOD_LSHIFT, true, false);
    push_key(SDL_SCANCODE_F11, 0, false, false);
    push_key(SDL_SCANCODE_F12, SDL_KMOD_LSHIFT, true, false);
    push_key(SDL_SCANCODE_F12, 0, false, false);
    settle();
    CHECK_EVENTS("key 68 down\nkey 68 up\nkey 69 down\nkey 69 up\n");

    CHECK(keyboard_set_lights(keyboard, LIGHT_CAPS_LOCK) == OK);
    settle();
    CHECK(SDL_RunOnMainThread(look, NULL, true));
    CHECK(strcmp(seen.title, "Two of Hearts [Caps]") == 0);
}

static void test_mouse(void)
{
    push_motion(5, 5);
    push_wheel(1, SDL_MOUSEWHEEL_NORMAL);
    push_button(1, true); /* captures */
    push_button(1, false);
    settle();
    CHECK_EVENTS("");

    push_motion(1.5f, -2);
    push_motion(0.5f, 0);
    push_button(3, true);
    push_button(3, false);
    push_button(2, true);
    push_button(2, false);
    push_wheel(0.5f, SDL_MOUSEWHEEL_NORMAL);
    push_wheel(0.5f, SDL_MOUSEWHEEL_NORMAL);
    push_wheel(2, SDL_MOUSEWHEEL_FLIPPED);
    settle();
    CHECK_EVENTS("move 1 -2\nmove 1 0\nbutton 2 down\nbutton 2 up\nbutton 3 down\nbutton 3 up\n"
                 "wheel 1\nwheel -2\n");

    /* Released with a button held: its release still comes. */
    push_button(1, true);
    push_key(SDL_SCANCODE_G, SDL_KMOD_RCTRL | SDL_KMOD_RALT, true, false);
    push_motion(5, 5);
    push_button(1, false);
    settle();
    CHECK_EVENTS("button 1 down\nbutton 1 up\n");
}

static void test_focus(void)
{
    push_button(1, true);
    push_button(1, false);
    push_button(1, true);
    push_key(SDL_SCANCODE_A, 0, true, false);
    push_window(SDL_EVENT_WINDOW_FOCUS_LOST);
    push_key(SDL_SCANCODE_A, 0, false, false);
    push_motion(5, 5); /* no longer captured */
    settle();
    CHECK_EVENTS("button 1 down\nkey 4 down\nkey 4 up\nbutton 1 up\n");
}

/* Ends by closing the window: test/pc/window.sh checks that it stops cleanly. */
static void run_events(void)
{
    test_keyboard();
    test_mouse();
    test_focus();
    if (atomic_load(&test_failures) > 0)
        test_end();
    push_window(SDL_EVENT_WINDOW_CLOSE_REQUESTED);
}

static void run_restart(void)
{
    char path[PATH_MAX];

    snprintf(path, sizeof path, "%s/mark", folder_path());
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    settle();
    if (fd >= 0) { /* the first run */
        CHECK(SDL_RunOnMainThread(change_place, NULL, true));
        settle();
        kernel_restart();
    }
    CHECK(SDL_RunOnMainThread(look, NULL, true));
    CHECK(seen.width == 700 && seen.height == 500);
    CHECK(seen.x == 30 && seen.y == 40);
    CHECK(getenv(WINDOW_PLACE) == NULL);
    test_end();
}

/* ---- Crashes. The kernel's threads are then stopped, but not SDL's. ---- */

static atomic_int beats;

static void beat(void *arg)
{
    (void)arg;
    for (;;)
        atomic_fetch_add(&beats, 1);
}

static int close_later(void *arg)
{
    (void)arg;
    SDL_Delay(1000);
    int before = atomic_load(&beats);
    SDL_Delay(200);
    test_print(atomic_load(&beats) == before ? "threads stopped\n" : "threads still running\n");
    push_window(SDL_EVENT_WINDOW_CLOSE_REQUESTED);
    return 0;
}

static void crash_in_event(uint16_t key)
{
    (void)key;
    kernel_crash("inside an event");
}

static Lock module_lock;

static void wait_in_event(uint16_t key)
{
    (void)key;
    lock(&module_lock);
}

static void prepare_crash(void)
{
    const char *no_close = getenv("TEST_NO_CLOSE");

    CHECK(thread_create("beat", beat, NULL, 4096, PRIORITY_NORMAL));
    if (!no_close || !*no_close)
        CHECK(SDL_CreateThread(close_later, "close", NULL));
    settle();
}

static void run_crash(void)
{
    prepare_crash();
    kernel_crash("in a thread");
}

static void run_crash_in_event(void)
{
    on_key = crash_in_event;
    prepare_crash();
    push_key(SDL_SCANCODE_A, 0, true, false);
    thread_sleep(FOREVER);
}

/* The window's thread is waiting for a lock that the crash leaves taken. */
static void run_crash_with_lock(void)
{
    on_key = wait_in_event;
    lock_init(&module_lock);
    lock(&module_lock);
    prepare_crash();
    push_key(SDL_SCANCODE_A, 0, true, false);
    settle();
    kernel_crash("with a lock");
}

static void run_crash_screen(void)
{
    static uint8_t memory[960 * 540];
    static const Color palette[2];
    GraphicsMode mode = { .width = 960, .height = 540, .colors = 256 };
    Framebuffer f;

    prepare_crash();
    CHECK(graphics_driver.crash_graphics_set_mode(&mode, palette, 2, memory, sizeof memory, &f)
          == OK);
    memset(f.pixels, 1, sizeof memory);
    usleep(300 * 1000); /* not thread_sleep: after a crash nothing of the kernel is used */
    kernel_crash("after the crash call");
}

static const struct {
    const char *name;
    void (*run)(void);
} cases[] = {
    { "events", run_events },
    { "restart", run_restart },
    { "crash", run_crash },
    { "crash-in-event", run_crash_in_event },
    { "crash-with-lock", run_crash_with_lock },
    { "crash-screen", run_crash_screen },
};

void kernel_main(void)
{
    const char *wanted = getenv("TEST_CASE");

    input_events_start();
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++)
        if (wanted && strcmp(wanted, cases[i].name) == 0) {
            cases[i].run();
            return;
        }
    test_print("no such case\n");
    test_exit(false);
}
