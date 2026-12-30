/* The emulator's window: shows the screen, and turns the PC's keyboard and mouse into the
 * emulator's. All of SDL stays in the program's first thread. */
#include <SDL3/SDL.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "devices/keyboard.h"
#include "kernel.h"
#include "pc.h"
#include "platform.h"

#define TITLE "Two of Hearts"
/* The size before the first mode. */
#define WIDTH 960
#define HEIGHT 540
#define TITLE_BAR 40 /* room for it when choosing the size: SDL can't tell before it opens */
#define FRAME_NS (SDL_NS_PER_SECOND / 60)
/* Asks the first thread to leave the kernel's code after a crash. */
#define CRASH_SIGNAL SIGRTMIN

static SDL_Window *window;
static SDL_Renderer *renderer;
static SDL_Texture *texture; /* the last picture; NULL before the first */
static int texture_width, texture_height;
static bool closed;
static bool captured; /* the mouse */
static float move_x, move_y, wheel; /* less than a whole step, for the next event */
static unsigned shown_lights;
static sigset_t signals;

/* The window's, for a restart, which happens in another thread. */
static pthread_mutex_t place_mutex = PTHREAD_MUTEX_INITIALIZER;
static SDL_Rect place;

static pthread_t window_thread;
static atomic_bool is_open, crashed;
static atomic_bool in_kernel; /* the window's thread is running code that may take a lock */
static sigjmp_buf way_out;

/* ---- The kernel's code, called by the window's thread. After a crash, whoever holds the lock
 * it waits for may never run again: then it leaves through way_out. ---- */

static void enter_kernel(void)
{
    atomic_store(&in_kernel, true);
    if (atomic_load(&crashed)) { /* the signal came just before */
        before_siglongjmp();
        siglongjmp(way_out, 1);
    }
}

static void leave_kernel(void)
{
    atomic_store(&in_kernel, false);
}

static void on_crash_signal(int number)
{
    (void)number;
    if (atomic_load(&in_kernel)) {
        before_siglongjmp();
        siglongjmp(way_out, 1);
    }
}

static void send_key(unsigned key, bool pressed)
{
    enter_kernel();
    input_key(key, pressed);
    leave_kernel();
}

static void send_button(unsigned button, bool pressed)
{
    enter_kernel();
    input_mouse_button(button, pressed);
    leave_kernel();
}

static void send_release_all(void)
{
    enter_kernel();
    input_release_all();
    leave_kernel();
}

static void save_screenshot(void)
{
    enter_kernel();
    screenshot_save();
    leave_kernel();
}

static void ask_for_kshell(void)
{
    enter_kernel();
    kshell_ask();
    leave_kernel();
}

/* ---- Opening and closing ---- */

static _Noreturn void fail(const char *action)
{
    fprintf(stderr, "cannot %s: %s\n", action, SDL_GetError());
    exit(1);
}

static void remember_place(void)
{
    SDL_Rect now;

    SDL_GetWindowPosition(window, &now.x, &now.y);
    SDL_GetWindowSize(window, &now.w, &now.h);
    pthread_mutex_lock(&place_mutex);
    place = now;
    pthread_mutex_unlock(&place_mutex);
}

bool window_is_open(void)
{
    return atomic_load(&is_open);
}

bool window_place(char *text, size_t size)
{
    if (!atomic_load(&is_open))
        return false;
    pthread_mutex_lock(&place_mutex);
    snprintf(text, size, WINDOW_PLACE "=%d %d %d %d", place.x, place.y, place.w, place.h);
    pthread_mutex_unlock(&place_mutex);
    return true;
}

/* Where it was before a restart; otherwise in the middle, at twice the size if it fits. */
static SDL_Rect choose_place(void)
{
    SDL_Rect r = { SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, WIDTH, HEIGHT };
    SDL_Rect before, room;
    const char *text = getenv(WINDOW_PLACE);

    if (text && sscanf(text, "%d %d %d %d", &before.x, &before.y, &before.w, &before.h) == 4 &&
        before.w > 0 && before.h > 0)
        r = before;
    else if (SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &room) &&
             room.w >= 2 * WIDTH && room.h >= 2 * HEIGHT + TITLE_BAR)
        r.w = 2 * WIDTH, r.h = 2 * HEIGHT;
    unsetenv(WINDOW_PLACE); /* a restart gives a new one */
    return r;
}

static SDL_Window *create_window(const SDL_Rect *r)
{
    SDL_PropertiesID p = SDL_CreateProperties();

    SDL_SetStringProperty(p, SDL_PROP_WINDOW_CREATE_TITLE_STRING, TITLE);
    SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_X_NUMBER, r->x);
    SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_Y_NUMBER, r->y);
    SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, r->w);
    SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, r->h);
    SDL_SetBooleanProperty(p, SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN, true);
    SDL_Window *w = SDL_CreateWindowWithProperties(p);
    SDL_DestroyProperties(p);
    return w;
}

void window_open(const sigset_t *wanted)
{
    signals = *wanted;
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1"); /* Ctrl-C is ours */
    SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "1");
    SDL_SetAppMetadata(TITLE, NULL, "two-of-hearts");
    if (!SDL_Init(SDL_INIT_VIDEO))
        fail("open the window");

    SDL_Rect r = choose_place();
    window = create_window(&r);
    if (!window)
        fail("open the window");
    renderer = SDL_CreateRenderer(window, NULL);
    if (!renderer)
        fail("draw in the window");
    remember_place();

    window_thread = pthread_self();
    struct sigaction action = { .sa_handler = on_crash_signal, .sa_flags = SA_RESTART };
    sigaction(CRASH_SIGNAL, &action, NULL);
    atomic_store(&is_open, true);
}

void window_close(void)
{
    atomic_store(&is_open, false);
    SDL_DestroyRenderer(renderer); /* and its texture */
    SDL_DestroyWindow(window);
    SDL_QuitSubSystem(SDL_INIT_VIDEO); /* not SDL_Quit: the drivers may still be playing sound */
    if (atomic_load(&crashed)) /* it was waiting for the window to be closed */
        end_crashed();
}

/* ---- Keyboard and mouse ---- */

static void capture_mouse(bool capture)
{
    captured = capture;
    move_x = move_y = wheel = 0;
    SDL_SetWindowRelativeMouseMode(window, capture);
}

/* The whole part of what has added up; the rest stays. */
static int take_whole(float *sum)
{
    int whole = (int)*sum;

    *sum -= (float)whole;
    return whole;
}

/* The window's own keys never reach the emulator. Neither does their release, since input.c
 * drops the release of a key that isn't held. */
static void handle_key_down(const SDL_KeyboardEvent *e)
{
    bool ctrl = e->mod & SDL_KMOD_CTRL;

    if (e->repeat)
        return;
    if (e->scancode == SDL_SCANCODE_F11 && ctrl && (e->mod & SDL_KMOD_SHIFT))
        save_screenshot();
    else if (e->scancode == SDL_SCANCODE_F12 && ctrl && (e->mod & SDL_KMOD_SHIFT))
        ask_for_kshell();
    else if (e->scancode == SDL_SCANCODE_G && ctrl && (e->mod & SDL_KMOD_ALT))
        capture_mouse(false);
    else
        send_key(e->scancode, true); /* SDL's numbers are USB's */
}

static void handle_button(const SDL_MouseButtonEvent *e)
{
    /* SDL's 2 is the middle one and 3 the right one. */
    unsigned button = e->button == 2 ? 3 : e->button == 3 ? 2 : e->button;

    if (!e->down)
        send_button(button, false); /* also for one held while the mouse was released */
    else if (captured)
        send_button(button, true);
    else
        capture_mouse(true);
}

static void handle_motion(const SDL_MouseMotionEvent *e)
{
    if (!captured)
        return;
    move_x += e->xrel;
    move_y += e->yrel;
    int x = take_whole(&move_x), y = take_whole(&move_y);
    enter_kernel();
    input_mouse_move(x, y);
    leave_kernel();
}

static void handle_wheel(const SDL_MouseWheelEvent *e)
{
    if (!captured)
        return;
    wheel += e->direction == SDL_MOUSEWHEEL_FLIPPED ? -e->y : e->y;
    int steps = take_whole(&wheel);
    enter_kernel();
    input_mouse_wheel(steps);
    leave_kernel();
}

static bool asks_to_close(const SDL_Event *e)
{
    return e->type == SDL_EVENT_WINDOW_CLOSE_REQUESTED || e->type == SDL_EVENT_QUIT;
}

static void handle_event(const SDL_Event *e)
{
    if (asks_to_close(e)) {
        closed = true;
        return;
    }
    switch (e->type) {
    case SDL_EVENT_KEY_DOWN:
        handle_key_down(&e->key);
        break;
    case SDL_EVENT_KEY_UP:
        send_key(e->key.scancode, false);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        handle_button(&e->button);
        break;
    case SDL_EVENT_MOUSE_MOTION:
        handle_motion(&e->motion);
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        handle_wheel(&e->wheel);
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        capture_mouse(false);
        send_release_all();
        break;
    case SDL_EVENT_WINDOW_MOVED:
    case SDL_EVENT_WINDOW_RESIZED:
        remember_place();
        break;
    }
}

/* ---- The picture ---- */

static void update_texture(const Snapshot *s)
{
    int width = (int)s->width, height = (int)s->height;

    if (!texture || width != texture_width || height != texture_height) {
        SDL_DestroyTexture(texture);
        texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB24, SDL_TEXTUREACCESS_STREAMING,
                                    width, height);
        if (!texture)
            kernel_crash("the window can't show %dx%d: %s", width, height, SDL_GetError());
        SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
        texture_width = width;
        texture_height = height;
    }
    SDL_UpdateTexture(texture, NULL, s->rgb, width * 3);
}

/* Black without a picture, as a monitor without a signal. */
static void draw(bool has_picture)
{
    SDL_SetRenderLogicalPresentation(renderer, texture ? texture_width : WIDTH,
                                     texture ? texture_height : HEIGHT,
                                     SDL_LOGICAL_PRESENTATION_LETTERBOX);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    if (has_picture)
        SDL_RenderTexture(renderer, texture, NULL, NULL);
    SDL_RenderPresent(renderer);
}

static void show_screen(void)
{
    Snapshot s;

    enter_kernel();
    bool has_picture = screen_snapshot(&s);
    leave_kernel();
    if (has_picture) {
        update_texture(&s);
        free(s.rgb);
    }
    draw(has_picture);
}

static void show_lights(void)
{
    unsigned lights = input_lights();
    char title[64];

    if (lights == shown_lights)
        return;
    shown_lights = lights;
    snprintf(title, sizeof title, "%s%s%s%s", TITLE, lights & LIGHT_NUM_LOCK ? " [Num]" : "",
             lights & LIGHT_CAPS_LOCK ? " [Caps]" : "",
             lights & LIGHT_SCROLL_LOCK ? " [Scroll]" : "");
    SDL_SetWindowTitle(window, title);
}

/* ---- After a kernel crash ---- */

/* One frame of it: the last picture, or kshell's, until the window is closed. No code that takes
 * a lock. */
static void show_crashed_frame(Sint32 wait_ms)
{
    SDL_Event e;
    Snapshot s;

    while (SDL_WaitEventTimeout(&e, wait_ms))
        if (asks_to_close(&e))
            end_crashed();
    if (screen_crash_snapshot(&s)) {
        update_texture(&s);
        free(s.rgb);
    }
    draw(texture != NULL);
}

static _Noreturn void show_after_crash(void)
{
    leave_kernel();
    SDL_SetWindowRelativeMouseMode(window, false);
    for (;;) {
        show_crashed_frame(1000 / 60);
        int number = sigtimedwait(&signals, NULL, &(struct timespec){ 0 });
        if (number == SIGINT || number == SIGTERM)
            end_crashed();
    }
}

void window_work_crashed(void)
{
    static uint64_t next_ns;

    /* Outside the kernel's code it was SDL that failed: it can't be used any more. */
    if (!atomic_load(&is_open) || !pthread_equal(pthread_self(), window_thread) ||
        !atomic_load(&in_kernel) || SDL_GetTicksNS() < next_ns)
        return;
    show_crashed_frame(0);
    next_ns = SDL_GetTicksNS() + FRAME_NS;
}

void window_crashed(void)
{
    if (!atomic_load(&is_open))
        return;
    threads_freeze();
    atomic_store(&crashed, true);
    if (!pthread_equal(pthread_self(), window_thread))
        pthread_kill(window_thread, CRASH_SIGNAL);
}

void window_wait_closed(void)
{
    int number;

    if (!atomic_load(&is_open))
        return;
    if (pthread_equal(pthread_self(), window_thread)) {
        if (atomic_load(&in_kernel)) {
            before_siglongjmp();
            siglongjmp(way_out, 1);
        }
        return; /* SDL itself failed: it can't be used any more */
    }
    /* The window's thread ends the program. Ctrl-C works here even if it can't. */
    do
        sigwait(&signals, &number);
    while (number != SIGINT && number != SIGTERM);
}

/* ---- The loop ---- */

static bool asked_to_stop(void)
{
    int number;

    while ((number = sigtimedwait(&signals, NULL, &(struct timespec){ 0 })) > 0) {
        if (number == SIGQUIT)
            ask_for_kshell();
        else if (number == SIGUSR1)
            save_screenshot();
        else
            return true;
    }
    return false;
}

/* Handles events until it is time for the next frame. */
static void handle_events(uint64_t end_ns)
{
    SDL_Event e;

    for (;;) {
        uint64_t now_ns = SDL_GetTicksNS();
        uint64_t left_ns = now_ns < end_ns ? end_ns - now_ns : 0;

        if (SDL_WaitEventTimeout(&e, (Sint32)((left_ns + 999999) / 1000000)))
            handle_event(&e);
        else if (left_ns == 0)
            return;
    }
}

void window_run(void)
{
    uint64_t frame_ns = SDL_GetTicksNS();

    if (sigsetjmp(way_out, 1) != 0)
        show_after_crash();
    while (!closed && !asked_to_stop()) {
        if (atomic_load(&crashed))
            show_after_crash();
        show_screen();
        show_lights();
        frame_ns = SDL_max(frame_ns + FRAME_NS, SDL_GetTicksNS()); /* late ones are lost */
        handle_events(frame_ns);
    }
    send_release_all();
}
