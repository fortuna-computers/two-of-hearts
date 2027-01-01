/* All the places where kshell shows, as one: the display, whose screen it borrows while it is
 * open, and the cable. Both get the same text. */
#include <string.h>

#include "devices/graphics.h"
#include "internal.h"
#include "log.h"
#include "part.h"
#include "platform.h"

/* ---- The borrowed screen ---- */

/* Held while writing, so that the screen can't go away in the middle. */
static Lock screen_lock;
static Device *screen;   /* the first that came, or NULL */
static bool screen_new;  /* it came, and display isn't open on it yet */
static bool screen_open; /* display writes on it */
static Display display;

static bool cable_left_out; /* only after a crash, before kshell opens */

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

#define COLORS 256
#define MOST_MODES 16

bool view_accepts_wide(const GraphicsMode *modes, unsigned count)
{
    for (unsigned i = 0; i < count; i++)
        if (modes[i].width == 960 && modes[i].height == 540 && modes[i].colors == COLORS)
            return modes[i].monitor == MONITOR_ACCEPTS;
    return false;
}

/* For a screen that has no mode. Its picture is black. */
static Error set_mode(Device *d)
{
    GraphicsMode modes[MOST_MODES];
    unsigned count = 0;
    Framebuffer unused;

    if (graphics_modes(d, modes, MOST_MODES, &count) != OK)
        count = 0;
    if (view_accepts_wide(modes, count < MOST_MODES ? count : MOST_MODES) &&
        graphics_set_mode(d, 960, 540, COLORS, 1, &unused) == OK)
        return OK;
    return graphics_set_mode(d, 800, 600, COLORS, 1, &unused);
}

/* The screen that has just come, or NULL. It is held, until device_end. */
static Device *begin_new_screen(void)
{
    lock(&screen_lock);
    Device *d = screen_new ? screen : NULL;
    screen_new = false;
    if (d && device_begin(d) != OK)
        d = NULL;
    unlock(&screen_lock);
    return d;
}

static Error open_display(Device *d)
{
    lock(&screen_lock);
    /* It may have gone meanwhile. */
    Error e = screen == d ? display_open(&display, d) : ERROR_GONE;
    if (e == OK)
        screen_open = true;
    unlock(&screen_lock);
    return e;
}

/* If the screen has just come, opens the display on it, in the mode that it has. True if it did. */
static bool take_new_screen(void)
{
    Device *d = begin_new_screen();

    if (!d)
        return false;

    Error e = open_display(d);
    if (e == ERROR_GONE) { /* no mode was set */
        e = set_mode(d);
        if (e == OK)
            e = open_display(d);
    }
    if (e != OK && e != ERROR_GONE)
        log_error("kshell", "%s: kshell shows only in the terminal: %s", d->name, error_text(e));
    device_end(d);
    return e == OK;
}

/* Until the module `screen` exists (14.9), which will take this over: a picture on the screen,
 * black unless a mode was already set, so that the monitor has a signal. */
static void prepare_screen(void)
{
    if (type_events("graphics")) /* it has a module */
        return;
    devices_borrow(&borrower.common);
    Device *d = begin_new_screen();
    if (d) {
        bool kept;
        Error e = graphics_close_text(d, &kept);

        if (e == ERROR_GONE)
            e = set_mode(d);
        if (e != OK && e != ERROR_GONE)
            log_error("kshell", "%s: cannot show the picture: %s", d->name, error_text(e));
        device_end(d);
    }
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
    take_new_screen();
    keyboard_open();
}

void view_close(void)
{
    keyboard_close();
    devices_return(&borrower.common);
    prepare_screen();
}

bool view_open_crashed(const GraphicsDriver *driver, bool with_cable)
{
    screen_open = driver && display_open_crashed(&display, driver) == OK;
    if (driver && !screen_open)
        return false;
    cable_left_out = !with_cable;
    if (with_cable)
        cable_open();
    return true;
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
    if (!part_after_crash() && take_new_screen()) {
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
    if (!cable_left_out)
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
    if (!cable_left_out)
        cable_move(column, row);
}

void view_restart_line(void)
{
    lock_screen();
    if (screen_open)
        display_restart_line(&display);
    unlock_screen();
    if (!cable_left_out)
        cable_restart_line();
}

void view_move_in_line(unsigned column)
{
    lock_screen();
    if (screen_open)
        display_move_in_line(&display, column);
    unlock_screen();
    if (!cable_left_out)
        cable_move_in_line(column);
}

void view_clear(void)
{
    lock_screen();
    if (screen_open)
        display_clear(&display);
    unlock_screen();
    if (!cable_left_out)
        cable_clear();
}
