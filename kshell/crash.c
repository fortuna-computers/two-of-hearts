/* Kshell after a kernel crash: the same one, but alone (alone.c). */
#include <string.h>

#include "internal.h"
#include "kernel.h"
#include "log.h"
#include "part.h"
#include "platform.h"

/* The reason is being shown. Still true in kshell_crashed: that crashed too. */
static bool showing;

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
    static ThreadInfo info;
    const Thread *self = thread_self();

    return self && thread_info(self, &info) ? info.name : "that isn't the kernel's";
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

void kshell_show_crash(void)
{
    parts_crashed();
    showing = true;
    if (kshell_start_screen(false)) {
        show_title();
        view_print(COLOR_NORMAL, "Press a key in the PC's terminal for kshell.\n");
    }
    showing = false;
}

void kshell_crashed(void)
{
    parts_crashed();
    if (showing || !kshell_start_screen(true))
        view_open_crashed(NULL, true);
    kshell_run(show_title);
}
