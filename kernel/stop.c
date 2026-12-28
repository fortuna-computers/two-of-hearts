#include "driver.h"
#include "fs.h"
#include "kernel.h"
#include "log.h"
#include "platform.h"
#include "process.h"

void kernel_stop(void)
{
    log_set_console(true); /* kshell may be open */
    processes_end(); /* first, since they may be using the drivers */
    fs_stop();
    drivers_stop();
    log_info("kernel", "stopped");
    log_drain();
}

_Noreturn void kernel_restart(void)
{
    log_set_console(true);
    processes_end();
    fs_stop();
    drivers_stop();
    log_info("kernel", "restarting");
    log_drain();
    platform_restart();
}
