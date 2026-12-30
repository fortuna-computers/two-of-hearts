#include <stdatomic.h>

#include "driver.h"
#include "fs.h"
#include "kernel.h"
#include "log.h"
#include "platform.h"
#include "process.h"
#include "settings.h"

void kernel_stop(void)
{
    log_set_console(true); /* kshell may be open */
    processes_end(); /* first, since they may be using the drivers */
    settings_stop();
    fs_stop();
    drivers_stop();
    log_info("kernel", "stopped");
    log_drain();
}

static _Noreturn void restart(bool empty)
{
    static atomic_flag begun = ATOMIC_FLAG_INIT;

    while (atomic_flag_test_and_set(&begun)) /* the first caller does it all */
        thread_sleep(FOREVER);
    log_set_console(true);
    processes_end();
    settings_stop();
    fs_stop();
    drivers_stop();
    log_info("kernel", empty ? "restarting, only with the PC link" : "restarting");
    log_drain();
    platform_restart(empty);
}

_Noreturn void kernel_restart(void)
{
    restart(false);
}

_Noreturn void kernel_restart_empty(void)
{
    restart(true);
}
