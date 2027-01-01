/* Kshell goes on alone, or only leaves a message: the other threads are frozen, perhaps with a lock taken, so from here on
 * nothing takes a lock, sleeps, or allocates memory. After a kernel crash, or because a command ends
 * the OS, or the computer is turned off. */
#include <string.h>

#include "devices/graphics.h"
#include "internal.h"
#include "kernel.h"
#include "part.h"
#include "platform.h"

bool kshell_start_screen(bool with_cable)
{
    for (Part *part = part_next(NULL); part; part = part_next(part)) {
        Driver *driver = (Driver *)part; /* if it is one */

        if (part->is_driver && driver->type && strcmp(driver->type, "graphics") == 0 &&
            view_open_crashed((GraphicsDriver *)driver, with_cable))
            return true;
    }
    return false;
}

void kshell_be_alone(void)
{
    if (part_after_crash())
        return;
    threads_freeze();
    parts_crashed();
    if (!kshell_start_screen(true))
        view_open_crashed(NULL, true);
}

void kshell_show_off(void)
{
    parts_crashed();
    if (kshell_start_screen(false))
        view_print(COLOR_NORMAL, "You can turn off the power now.\nTo start again, press the reset button.\n");
}
