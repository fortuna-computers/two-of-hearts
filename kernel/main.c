#include "driver.h"
#include "kernel.h"
#include "log.h"
#include "version.h" /* the Makefile writes it */

void kernel_main(void)
{
    log_info("kernel", "Two of Hearts %s", VERSION);
    drivers_start(platform_drivers);
    log_info("kernel", "started");
}
