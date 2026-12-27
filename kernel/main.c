#include "driver.h"
#include "fs.h"
#include "kernel.h"
#include "kshell.h"
#include "log.h"
#include "program.h"
#include "version.h" /* the Makefile writes it */

void kernel_main(void)
{
    log_info("kernel", "Two of Hearts %s", VERSION);
    programs_init();
    fs_init();
    drivers_start(platform_drivers);
    fs_start();
    kshell_init();
    log_info("kernel", "started");
}
