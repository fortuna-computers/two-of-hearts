/* The start of the whole OS, for the daily build (main.c) and the test build (test/build/main.c). */
#include "driver.h"
#include "fs.h"
#include "kernel.h"
#include "kshell.h"
#include "module.h"
#include "platform.h"
#include "resolver.h"

void kernel_start(void)
{
    resolver_init();
    modules_init();
    drivers_start(platform_drivers);
    fs_start();
    kshell_init();
}
