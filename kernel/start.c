/* The start of the whole OS. */
#include <stdatomic.h>

#include "driver.h"
#include "fs.h"
#include "kernel.h"
#include "kshell.h"
#include "log.h"
#include "module.h"
#include "pc-link/pc-link.h"
#include "platform.h"
#include "process.h"
#include "resolver.h"
#include "settings.h"

static atomic_bool whole; /* or it is starting */

void kernel_start(Driver *const *drivers)
{
    atomic_store(&whole, true);
    resolver_init();
    modules_init();
    drivers_start(drivers);
    fs_start();
    settings_start(); /* the card is mounted */
    processes_start_thread();
    kshell_init();
}

bool kernel_is_whole(void)
{
    return atomic_load(&whole);
}

bool kernel_start_rest(void)
{
    if (atomic_exchange(&whole, true))
        return false;
    kernel_start(platform_drivers);
    pc_link_add_to_proc();
    log_info("kernel", "started");
    return true;
}
