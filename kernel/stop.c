#include "driver.h"
#include "kernel.h"
#include "log.h"
#include "platform.h"

void kernel_stop(void)
{
    drivers_stop();
    log_info("kernel", "stopped");
}

_Noreturn void kernel_restart(void)
{
    drivers_stop();
    log_info("kernel", "restarting");
    platform_restart();
}
