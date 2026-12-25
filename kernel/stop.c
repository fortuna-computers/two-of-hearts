#include "kernel.h"
#include "log.h"
#include "platform.h"

void kernel_stop(void)
{
    log_info("kernel", "stopped");
}

_Noreturn void kernel_restart(void)
{
    log_info("kernel", "restarting");
    platform_restart();
}
