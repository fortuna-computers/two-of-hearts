/* Kshell after a kernel crash: the same one, but alone. The other threads are frozen, perhaps
 * with a lock taken, so from here on nothing takes a lock, sleeps, or allocates memory. */
#include <string.h>

#include "devices/screen.h"
#include "internal.h"
#include "kernel.h"
#include "log.h"
#include "part.h"
#include "platform.h"
#include "platform_limits.h"

/* The first screen whose driver can start it again. False if there is none. */
static bool start_screen(ScreenMode *mode, Framebuffer *framebuffer)
{
    for (Part *part = part_next(NULL); part; part = part_next(part)) {
        Driver *driver = (Driver *)part; /* if it is one */

        if (!part->is_driver || !driver->type || strcmp(driver->type, "screen") != 0)
            continue;
        ScreenDriver *screen = (ScreenDriver *)driver;
        *mode = (ScreenMode){ 0 }; /* the one it had */
        if (screen->crash_screen_set_mode &&
            screen->crash_screen_set_mode(mode, display_palette, DISPLAY_COLORS, NULL, 0,
                                          framebuffer) == OK &&
            mode->colors == DISPLAY_COLORS)
            return true;
    }
    return false;
}

/* The CRASH line is the last one of the log. */
static const char *crash_reason(void)
{
    static const char mark[] = "CRASH: ";
    static char lines[2 * LOG_LINE_MAX]; /* room for a line that the crash cut before it */
    size_t size = log_read(lines, sizeof lines - 1);
    const char *found = NULL;

    lines[size] = '\0';
    if (size > 0 && lines[size - 1] == '\n')
        lines[size - 1] = '\0';
    for (const char *next = strstr(lines, mark); next; next = strstr(next + 1, mark))
        found = next + sizeof mark - 1;
    return found ? found : "unknown reason";
}

static const char *thread_name(void)
{
    static ThreadInfo threads[KSHELL_THREADS];
    const Thread *self = thread_self();
    size_t count = threads_list(threads, KSHELL_THREADS);

    for (size_t i = 0; self && i < count && i < KSHELL_THREADS; i++)
        if (threads[i].thread == self)
            return threads[i].name;
    return "that isn't the kernel's";
}

static void show_title(void)
{
    kshell_show_version();
    view_print(COLOR_ERROR, "The kernel crashed: ");
    view_print(COLOR_ERROR, crash_reason());
    view_print(COLOR_NORMAL, "\nIn the thread ");
    view_print(COLOR_NORMAL, thread_name());
    view_print(COLOR_DIM, "\nAll else has stopped. "
                          "restart starts again; help lists the commands.\n");
}

void kshell_crashed(void)
{
    ScreenMode mode;
    Framebuffer framebuffer;

    parts_crashed();
    bool has_screen = start_screen(&mode, &framebuffer);
    view_open_crashed(has_screen ? &framebuffer : NULL, mode.width, mode.height);
    kshell_run(show_title);
}
