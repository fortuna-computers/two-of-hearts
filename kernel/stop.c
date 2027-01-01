#include <stdatomic.h>

#include "driver.h"
#include "fs.h"
#include "kernel.h"
#include "log.h"
#include "platform.h"
#include "process.h"
#include "settings.h"

/* Nothing may be stopped twice, so of several ends at once only the first counts. */
enum { RUNNING, STOPPING, RESTARTING, TURNING_OFF, ALL_CLOSED };
static atomic_int state = RUNNING;

static void close_all(void)
{
    log_set_console(true); /* kshell may be open */
    processes_end(); /* first, since they may be using the drivers */
    settings_stop();
    fs_stop();
}

/* Returns only to the first caller. */
static void begin_end(int kind)
{
    int before = RUNNING;

    if (!atomic_compare_exchange_strong(&state, &before, kind))
        for (;;)
            thread_sleep(FOREVER);
}

void kernel_stop(void)
{
    int before = RUNNING;

    atomic_compare_exchange_strong(&state, &before, STOPPING);
    if (before == TURNING_OFF || before == ALL_CLOSED) /* by kernel_power_off, and the drivers are left */
        while (atomic_load(&state) != ALL_CLOSED)
            thread_sleep(1);
    else
        close_all();
    drivers_stop();
    log_info("kernel", "stopped");
    log_drain();
}

static _Noreturn void restart(bool empty)
{
    begin_end(RESTARTING);
    close_all();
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

/* Without drivers_stop: a board still has to show something on the screen. */
_Noreturn void kernel_power_off(void)
{
    begin_end(TURNING_OFF);
    close_all();
    log_info("kernel", "off: the power can be turned off now");
    log_drain();
    atomic_store(&state, ALL_CLOSED);
    platform_power_off();
}
