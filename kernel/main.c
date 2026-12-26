#include "driver.h"
#include "kernel.h"
#include "log.h"
#include "program.h"
#include "version.h" /* the Makefile writes it */

void kernel_main(void)
{
    log_info("kernel", "Two of Hearts %s", VERSION);
    programs_init();
    drivers_start(platform_drivers);
    log_info("kernel", "started");
}
