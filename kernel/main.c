#include "driver.h"
#include "kernel.h"
#include "log.h"
#include "pc-link/pc-link.h"
#include "version.h" /* the Makefile writes it */

void kernel_main(void)
{
    log_info("kernel", "Two of Hearts %s", VERSION);
    pc_link_init(NULL);
    log_start();
    kernel_start(platform_drivers);
    pc_link_start();
    log_info("kernel", "started");
}
