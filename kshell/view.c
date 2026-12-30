/* All the places where kshell shows, as one: the display, whose screen it borrows while it is
 * open, and the cable. Both get the same text. */
#include <string.h>

#include "devices/graphics.h"
#include "internal.h"
#include "log.h"
#include "part.h"
#include "platform.h"

/* ---- The borrowed screen ---- */

/* Held while drawing, so that the framebuffer can't go away in the middle. */
static Lock screen_lock;
static Device *screen;   /* the first that came, or NULL */
static bool screen_new;  /* it came, and has no mode yet */
static bool screen_open; /* display draws on it */
/* The last screen about which the log said that it has no framebuffer. */
static Device *without_framebuffer;
static Display display;

/* After a crash there is only one thread, and the lock may be taken for ever. */
static void lock_screen(void)
{
    if (!part_after_crash())
        lock(&screen_lock);
}

static void unlock_screen(void)
{
    if (!part_after_crash())
        unlock(&screen_lock);
}

/* It runs in the thread "drivers", which must not wait for a mode to be set: view_wait_key will
 * see it in at most 10 ms. */
static void added_event(Device *d)
{
    lock(&screen_lock);
    if (!screen) {
        screen = d;
        screen_new = true;
    }
    unlock(&screen_lock);
}

static void removed_event(Device *d, bool restarting)
{
    (void)restarting;
    lock(&screen_lock);
    if (screen == d) {
        screen = NULL;
        screen_new = screen_open = false;
    }
    unlock(&screen_lock);
}

static void ignore_event(Device *d)
{
    (void)d;
}

static GraphicsEvents borrower = {
    .common = { "graphics", added_event, removed_event },
    .frame_event = ignore_event,
    .drawn_event = ignore_event,
};

typedef struct {
    uint16_t width, height;
} Size;

static bool monitor_refuses(Device *d, Size size)
{
    GraphicsMode modes[16];
    unsigned count = 0;

    if (graphics_modes(d, modes, 16, &count) != OK)
        return false; /* setting it will tell */
    for (unsigned i = 0; i < count && i < 16; i++)
        if (modes[i].width == size.width && modes[i].height == size.height &&
            modes[i].colors == DISPLAY_COLORS)
            return modes[i].monitor == MONITOR_REFUSES;
    return false;
}

/* The first of the two modes that works, with this palette. */
static Error set_mode(Device *d, const Color *palette, Size *size, Framebuffer *framebuffer)
{
    static const Size sizes[] = { { 960, 540 }, { 800, 600 } };
    Error e = ERROR_NOT_SUPPORTED; /* the monitor refuses both */

    for (unsigned i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        *size = sizes[i];
        if (monitor_refuses(d, *size))
            continue;
        e = graphics_set_mode(d, size->width, size->height, DISPLAY_COLORS, 1, framebuffer);
        if (e == OK)
            e = graphics_set_palette(d, 0, DISPLAY_COLORS, palette);
        if (e == OK)
            break;
    }
    return e;
}

/* If the screen has just come, sets its mode. The display then draws on it, unless it is only to
 * be black. True if there is now a mode that the display can use: it has a framebuffer. */
static bool take_new_screen(const Color *palette, bool draw)
{
    Size size;
    Framebuffer framebuffer;

    lock(&screen_lock);
    Device *d = screen_new ? screen : NULL;
    screen_new = false;
    if (d && device_begin(d) != OK)
        d = NULL;
    unlock(&screen_lock);
    if (!d)
        return false;

    Error e = set_mode(d, palette, &size, &framebuffer);
    if (e != OK && e != ERROR_GONE)
        log_error("kshell", "%s: cannot set a mode: %s", d->name, error_text(e));
    lock(&screen_lock);
    bool good = e == OK && screen == d; /* it may have gone meanwhile, with its framebuffer */
    if (good && !framebuffer.pixels) {
        /* Once per screen, which comes again each time that kshell borrows it. */
        if (without_framebuffer != d)
            log_info("kshell", "%s: no framebuffer: kshell shows only in the terminal", d->name);
        without_framebuffer = d;
        good = false;
    }
    if (good && draw) {
        display_open(&display, &framebuffer, size.width, size.height);
        screen_open = true;
    }
    unlock(&screen_lock);
    device_end(d);
    return good;
}

/* Until the module `screen` exists (14.9), which will take this over: a black screen in the
 * mode of the GUI, so that a crash finds a framebuffer. */
static void prepare_screen(void)
{
    static const Color black[DISPLAY_COLORS];

    if (type_events("graphics")) /* it has a module */
        return;
    devices_borrow(&borrower.common);
    take_new_screen(black, false);
    devices_return(&borrower.common);
}

/* ---- Opening and closing ---- */

void view_prepare(void)
{
    lock_init(&screen_lock);
    keyboard_init();
    prepare_screen();
}

void view_open(void)
{
    devices_borrow(&borrower.common);
    take_new_screen(display_palette, true);
    keyboard_open();
}

void view_close(void)
{
    keyboard_close();
    devices_return(&borrower.common);
    prepare_screen();
}

void view_open_crashed(const Framebuffer *framebuffer, unsigned width, unsigned height)
{
    screen_open = framebuffer != NULL;
    if (framebuffer)
        display_open(&display, framebuffer, width, height);
    cable_open();
}

/* ---- The size: what fits in both ---- */

/* 0 is a place that doesn't count. */
static unsigned smaller(unsigned a, unsigned b, unsigned neither)
{
    if (a == 0 && b == 0)
        return neither;
    if (a == 0 || b == 0)
        return a + b;
    return a < b ? a : b;
}

unsigned view_columns(void)
{
    lock_screen();
    unsigned columns = screen_open ? display.columns : 0;
    unlock_screen();
    return smaller(columns, cable_columns(), 80);
}

unsigned view_rows(void)
{
    lock_screen();
    unsigned rows = screen_open ? display.rows : 0;
    unlock_screen();
    return smaller(rows, cable_rows(), 24);
}

/* ---- Keys and text ---- */

bool view_read_key(KshellKey *key)
{
    return cable_read_key(key) || (!part_after_crash() && keyboard_read_key(key));
}

bool view_look_key(KshellKey *key)
{
    if (!part_after_crash() && take_new_screen(display_palette, true)) {
        *key = KEY_NEW_SCREEN;
        return true;
    }
    return view_read_key(key);
}

KshellKey view_wait_key(void)
{
    KshellKey key;

    while (!view_look_key(&key))
        kshell_wait(10);
    return key;
}

void view_write(KshellColor color, const char *text, size_t size)
{
    lock_screen();
    if (screen_open)
        display_write(&display, color, text, size);
    unlock_screen();
    cable_write(color, text, size);
}

void view_print(KshellColor color, const char *text)
{
    view_write(color, text, strlen(text));
}

void view_move(unsigned column, unsigned row)
{
    lock_screen();
    if (screen_open)
        display_move(&display, column, row);
    unlock_screen();
    cable_move(column, row);
}

void view_restart_line(void)
{
    lock_screen();
    if (screen_open)
        display_restart_line(&display);
    unlock_screen();
    cable_restart_line();
}

void view_move_in_line(unsigned column)
{
    lock_screen();
    if (screen_open)
        display_move_in_line(&display, column);
    unlock_screen();
    cable_move_in_line(column);
}
