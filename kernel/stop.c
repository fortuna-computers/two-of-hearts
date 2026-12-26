#include "driver.h"
#include "kernel.h"
#include "log.h"
#include "platform.h"
#include "program.h"

void kernel_stop(void)
{
    programs_stop(); /* first, since they may be using the drivers */
    drivers_stop();
    log_info("kernel", "stopped");
}

_Noreturn void kernel_restart(void)
{
    programs_stop();
    drivers_stop();
    log_info("kernel", "restarting");
    platform_restart();
}
