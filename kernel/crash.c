#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "kernel.h"
#include "platform.h"

_Noreturn void kernel_crash(const char *format, ...)
{
    static char text[256]; /* the crash may be a full stack or no memory */
    va_list args;

    va_start(args, format);
    vsnprintf(text, sizeof text, format, args);
    va_end(args);

    console_write("CRASH: ", 7);
    console_write(text, strlen(text));
    console_write("\n", 1);
    platform_halt();
}
