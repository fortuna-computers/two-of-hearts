/* The module screen: the device, the thread that prepares it when it comes, the folder /dev/screen, and the part. */
#include "screen/screen.h"

#include <string.h>

#include "kernel.h"
#include "log.h"
#include "module.h"
#include "platform_limits.h"
#include "resolver.h"
#include "resolver/folder.h"
#include "screen/first-mode.h"
#include "screen/frames.h"
#include "screen/mode.h"
#include "screen/pixels.h"
#include "screen/screenshot.h"
#include "screen/text.h"

Lock screen_lock;
ScreenState screen_state = { .pictures = 1 };

/* All with screen_lock. */
static Device *screen;      /* the first that came, or NULL */
static bool screen_new;     /* it came, and the thread hasn't seen it yet */
static bool screen_ready;   /* the thread has given it a mode */
static bool text_mode_open; /* in the driver, as far as is known here */
static unsigned driver_restarts; /* when the picture was last looked at */

static Thread *thread;

static const char device_type[] = "graphics"; /* of the devices */

static const Value values[] = {
    { "width", VALUE_UNSIGNED, &screen_state.width, .help = "of the picture; 0 until a screen comes" },
    { "height", VALUE_UNSIGNED, &screen_state.height, .help = "the same" },
    { "pictures", VALUE_UNSIGNED, &screen_state.pictures, .help = "1, or 2: one shows while a program draws the other" },
    { "mode_changes", VALUE_UNSIGNED, &screen_state.mode_changes, .help = "of the size or the pictures, by programs" },
    { "swaps", VALUE_UNSIGNED, &screen_state.swaps, .help = "of the two pictures" },
    { "screenshots", VALUE_UNSIGNED, &screen_state.screenshots, .help = "that were taken" },
    { "text_mode", VALUE_BOOL, &screen_state.text_mode, .change = screen_change_text_mode,
      .help = "the text of /dev/screen/text shows, and not the picture" },
    { "columns", VALUE_UNSIGNED, &screen_state.columns, .help = "of the text; 0 until a screen comes" },
    { "rows", VALUE_UNSIGNED, &screen_state.rows, .help = "the same" },
    { "flushes", VALUE_UNSIGNED, &screen_state.flushes, .help = "of the text" },
    { "cells_sent", VALUE_UNSIGNED, &screen_state.cells_sent, .help = "characters that went to the driver" },
    { 0 },
};

static Part part = { .name = "screen", .lock = &screen_lock, .values = values };

/* ---- The text mode of the driver ---- */

Device *screen_showing_text(void)
{
    return text_mode_open ? screen : NULL;
}

Error screen_driver_answer(Error e)
{
    if (e == OK || e == ERROR_GONE) /* it went away: removed_event comes, and with the next one all is shown */
        return OK;
    if (e == ERROR_BAD_REQUEST) {
        if (text_mode_open)
            log_error("screen", "%s: something else ended the text mode, until text_mode is turned on again",
                      screen->name);
        text_mode_open = false;
        return OK;
    }
    log_error("screen", "%s: cannot show the text: %s", screen->name, error_text(e));
    part_count_error(&part, e);
    return e;
}

static unsigned at_most(unsigned number, unsigned count)
{
    return number < count ? number : count - 1;
}

/* Whether the grid fits the screen. */
static Error use_size(unsigned columns, unsigned rows)
{
    bool changed;
    Error e = text_set_size(columns, rows, &changed);

    if (e != OK)
        columns = rows = 0;
    screen_state.columns = columns;
    screen_state.rows = rows;
    if (e == OK) {
        screen_state.cursor_column = at_most(screen_state.cursor_column, columns);
        screen_state.cursor_row = at_most(screen_state.cursor_row, rows);
    }
    if (changed)
        resolver_changed(&screen_settings, "");
    return e;
}

/* A fault, in the log and in the counts. */
static void count_fault(const char *what, Error e)
{
    log_error("screen", "%s: cannot %s: %s", screen->name, what, error_text(e));
    part_count_error(&part, e);
}

/* ---- The mode and its pictures ---- */

/* Takes the size and the pictures that the screen has now. new_mode: it was just set. ERROR_GONE: no mode is set. Other
 * faults are in the log. */
static Error use_mode(Device *d, bool new_mode)
{
    GraphicsMode mode;
    Framebuffer framebuffer;
    PartCounts counts;
    unsigned pictures;
    bool changed;
    Error e = graphics_current_mode(d, &mode, &pictures, &framebuffer);

    if (e != OK) { /* the driver started again: what was drawn is gone */
        pixels_lose();
        if (e != ERROR_GONE)
            count_fault("tell its mode", e);
        return e;
    }
    /* It may have started again while kshell had the screen, and kshell then set the same mode. */
    part_counts(&d->driver->part, &counts);
    bool lost = new_mode || pictures != screen_state.pictures || counts.restarts != driver_restarts;
    driver_restarts = counts.restarts;
    e = pixels_set(&mode, pictures, &framebuffer, lost, &changed);
    if (e != OK)
        count_fault("give the picture to programs", e);
    changed |= screen_state.width != mode.width || screen_state.height != mode.height;
    screen_state.width = mode.width;
    screen_state.height = mode.height;
    screen_state.pictures = pictures;
    if (changed)
        resolver_changed(&screen_settings, "");
    return OK;
}

/* As screen_show_wanted, also before the others may use the screen. */
static Error show_wanted(Device *d)
{
    Error e = pixels_swap(d);

    if (e == OK || e == ERROR_GONE) /* it went away: the next one gets it */
        return OK;
    if (e == ERROR_BAD_REQUEST) { /* such as the action test_picture of the Nano */
        log_error("screen", "%s: something else changed its mode", d->name);
        use_mode(d, true);
        return ERROR_GONE;
    }
    count_fault("show the other picture", e);
    return e;
}

Error screen_show_wanted(void)
{
    return screen_ready ? show_wanted(screen) : OK;
}

/* ---- What shows ---- */

/* A fault is in the log. */
static Error close_text(Device *d)
{
    bool picture_kept = true;
    Error e = graphics_close_text(d, &picture_kept);

    text_mode_open = false;
    if (e == OK && !picture_kept) {
        log_info("screen", "%s: the picture was lost", d->name);
        Error renewed = pixels_renew();
        if (renewed != OK)
            count_fault("give the picture to programs", renewed);
        show_wanted(d);
        resolver_changed(&screen_settings, "");
    }
    return screen_driver_answer(e);
}

/* Shows what the settings say. It begins with the text mode also for the picture, since only that tells the size.
 * ERROR_GONE: no mode is set. Faults are in the log. */
static Error show(Device *d)
{
    unsigned columns, rows;
    Error e = graphics_open_text(d, &columns, &rows);

    if (e == ERROR_GONE)
        return e;
    if (e == OK) {
        text_mode_open = true;
        e = use_size(columns, rows);
        if (e == OK && screen_state.text_mode)
            return text_show_all();
        Error closed = close_text(d);
        if (e == OK)
            return closed;
    }
    return screen_driver_answer(e);
}

Error screen_set_text_mode(bool on, bool *shown)
{
    bool was_on = screen_state.text_mode;

    *shown = false;
    screen_state.text_mode = on;
    if (!screen_ready) /* it counts when the screen is */
        return OK;
    if (on && !text_mode_open) {
        *shown = true;
        Error e = show(screen);
        return e == ERROR_GONE ? OK : e;
    }
    return !on && was_on ? close_text(screen) : OK;
}

Error screen_set_size(int64_t width, int64_t height, unsigned pictures, bool *changed)
{
    *changed = false;
    if (width == screen_state.width && height == screen_state.height &&
        (!pictures || pictures == screen_state.pictures))
        return OK;
    if (!screen)
        return device_exists(device_type) ? ERROR_IN_USE : ERROR_GONE;
    if (!screen_ready)
        return ERROR_GONE;
    Error e = device_begin(screen);
    if (e != OK)
        return e;
    e = mode_set(screen, width, height, pictures);
    if (e == OK) {
        *changed = true;
        screen_state.mode_changes++;
        text_mode_open = false; /* the new mode ended it */
        e = use_mode(screen, true);
        if (e == OK)
            e = show(screen);
        if (e == ERROR_GONE) /* it went away just now: the next one gets this size */
            e = OK;
    } else if (e != ERROR_BAD_REQUEST && e != ERROR_NOT_SUPPORTED && e != ERROR_GONE) {
        count_fault("change the size", e);
    }
    device_end(screen);
    return e;
}

void screen_ask_modes(void)
{
    lock(&screen_lock);
    if (screen_ready && device_begin(screen) == OK) {
        Error e = mode_ask(screen);

        if (e != OK && e != ERROR_GONE)
            count_fault("list its modes", e);
        device_end(screen);
    }
    unlock(&screen_lock);
}

/* ---- The device ---- */

/* In the thread "drivers", which must not wait for a mode to be set. */
static void added_event(Device *d)
{
    lock(&screen_lock);
    if (!screen) {
        screen = d;
        screen_new = true;
    }
    unlock(&screen_lock);
    thread_wake(thread);
}

static void removed_event(Device *d, bool restarting)
{
    (void)restarting;
    lock(&screen_lock);
    if (screen == d) {
        screen = NULL;
        screen_new = screen_ready = text_mode_open = false;
        frames_come_from(NULL);
    }
    unlock(&screen_lock);
}

/* Perhaps in an interrupt. */
static void frame_event(Device *d)
{
    if (frames_count(d))
        thread_wake(thread);
}

static void ignore_event(Device *d)
{
    (void)d;
}

static GraphicsEvents drivers_events = {
    .common = { device_type, added_event, removed_event },
    .frame_event = frame_event,
    .drawn_event = ignore_event,
};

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

/* With screen_lock. False: it has no mode yet. */
static bool use_screen(Device *d)
{
    if (use_mode(d, false) == ERROR_GONE)
        return false;
    show_wanted(d);
    Error e = palette_prepare(d);
    if (e != OK && e != ERROR_GONE)
        count_fault("give its palette", e);
    e = mode_ask(d);
    if (e != OK && e != ERROR_GONE)
        count_fault("list its modes", e);
    return show(d) != ERROR_GONE;
}

/* From here on the others use it too. False: it has no mode yet. */
static bool start_using(Device *d)
{
    bool has_mode = true;

    lock(&screen_lock);
    if (screen == d) /* or else it went away meanwhile, or kshell waits for it: its mode must stay */
        screen_ready = has_mode = use_screen(d);
    if (screen_ready)
        frames_come_from(d);
    unlock(&screen_lock);
    return has_mode;
}

static void prepare(Device *d)
{
    if (start_using(d))
        return;
    Error e = screen_set_first_mode(d); /* slow, so without the lock */
    if (e == OK)
        start_using(d);
    else if (e != ERROR_GONE) {
        log_error("screen", "%s: cannot set a mode: %s", d->name, error_text(e));
        part_count_error(&part, e);
    }
}

static void run_screen(void *arg)
{
    (void)arg;
    for (;;) {
        Device *d = begin_new_screen();

        if (d) {
            prepare(d);
            device_end(d);
        } else if (!frames_tell()) {
            thread_sleep(FOREVER);
        }
    }
}

/* ---- The folder ---- */

typedef enum { TEXT, PIXELS, SECOND_PIXELS, PALETTE, FRAMES, SCREENSHOT, SETTINGS, FILES } File;
static const struct {
    const char *name;
    ResourceType type;
    /* With screen_lock. size: of the blocks. */
    Error (*open)(Resource **resource);
    uint64_t (*size)(void);
    bool (*exists)(void); /* NULL: always */
    bool read_only;
} files[FILES] = {
    [TEXT] = { "text", RESOURCE_BLOCK, text_open, text_size, NULL, false },
    [PIXELS] = { "pixels0", RESOURCE_BLOCK, pixels_open, pixels_size, pixels_exist, false },
    [SECOND_PIXELS] = { "pixels1", RESOURCE_BLOCK, pixels_open_second, pixels_size, pixels_second_exists, false },
    [PALETTE] = { "palette", RESOURCE_BLOCK, palette_open, palette_size, palette_exists, false },
    [FRAMES] = { "frames", RESOURCE_STREAM, frames_open, NULL, NULL, true },
    [SCREENSHOT] = { "screenshot", RESOURCE_BLOCK, screenshot_open, screenshot_size, pixels_exist, true },
    [SETTINGS] = { "settings", RESOURCE_DATABASE, NULL, NULL, NULL, false },
};

/* Is it there, on this screen? */
static bool exists(File file)
{
    if (!files[file].exists)
        return true;
    lock(&screen_lock);
    bool there = files[file].exists();
    unlock(&screen_lock);
    return there;
}

/* The one whose name the path begins with, and in *after what follows it; or FILES. */
static File find_file(const char *path, const char **after)
{
    size_t length = strcspn(path, "/");
    int i = 0;

    *after = path + length;
    while (i < FILES && (length != strlen(files[i].name) || memcmp(path, files[i].name, length) != 0))
        i++;
    return i < FILES && exists((File)i) ? (File)i : FILES;
}

static Details details_of(File file)
{
    Details details = { .type = files[file].type };

    if (files[file].size) {
        lock(&screen_lock);
        details.size = files[file].size();
        unlock(&screen_lock);
    }
    return details;
}

static Error list_folder(Resource *resource, const char *inside, Names *names)
{
    const char *after;
    File file = find_file(inside, &after);
    Error e = OK;

    (void)resource;
    if (*inside && (file == FILES || *after))
        return ERROR_NOT_FOUND;
    if (*inside) {
        Details details = details_of(file);
        return folder_list_fields(&details, names);
    }
    for (int i = 0; i < FILES && e == OK; i++) {
        Details details = details_of((File)i);
        if (exists((File)i))
            e = names_add(names, files[i].name, &details);
    }
    return e;
}

static Error get_in_folder(Resource *resource, const char *key, DbValue *value)
{
    const char *after;
    File file = find_file(key, &after);

    (void)resource;
    if (file == FILES)
        return ERROR_NOT_FOUND;
    Details details = details_of(file);
    return folder_get(&details, NULL, *after ? after + 1 : "", value);
}

static Resource folder = { .type = RESOURCE_FOLDER, .list = list_folder, .get = get_in_folder };

static Error open_inside(void *instance, const char *inside, unsigned how, Resource **resource)
{
    const char *after;
    File file = find_file(inside, &after);
    Error e = OK;

    (void)instance;
    if (*inside && file == FILES)
        return ERROR_FILE_NOT_FOUND;
    if (*after)
        return ERROR_FILE_NOT_FOLDER;
    if (how & OPEN_NEW)
        return ERROR_FILE_EXISTS;
    if (file != FILES && files[file].read_only && (how & OPEN_WRITE))
        return ERROR_FILE_READ_ONLY;
    if (file != FILES && files[file].open) {
        lock(&screen_lock);
        e = files[file].open(resource);
        unlock(&screen_lock);
    } else {
        *resource = *inside ? &screen_settings : &folder;
    }
    return e;
}

/* ---- The start ---- */

void screen_module_init(void)
{
    lock_init(&screen_lock);
    part_register(&part);
    thread = thread_create("screen", run_screen, NULL, SCREEN_STACK_SIZE, PRIORITY_NORMAL);
    if (!thread || !resolver_add("screen", open_inside, NULL))
        kernel_crash("no memory for the module screen");
    events_register(&drivers_events.common);
}

MODULE(screen_module_init);
