/* The start of the whole OS, for the daily build (main.c) and the test build (test/build/main.c). */
#include "driver.h"
#include "fs.h"
#include "kernel.h"
#include "kshell.h"
#include "module.h"
#include "platform.h"
#include "process.h"
#include "resolver.h"

void kernel_start(Driver *const *drivers)
{
    resolver_init();
    modules_init();
    drivers_start(drivers);
    fs_start();
    processes_start_thread();
    kshell_init();
}
