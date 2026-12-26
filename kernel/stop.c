#include "driver.h"
#include "kernel.h"
#include "log.h"
#include "platform.h"
#include "program.h"

void kernel_stop(void)
{
    log_set_console(true); /* kshell may be open */
    programs_stop(); /* first, since they may be using the drivers */
    drivers_stop();
    log_info("kernel", "stopped");
}

_Noreturn void kernel_restart(void)
{
    log_set_console(true);
    programs_stop();
    drivers_stop();
    log_info("kernel", "restarting");
    platform_restart();
}
