#include "driver.h"
#include "first-program.h"
#include "kernel.h"
#include "log.h"
#include "pc-link/pc-link.h"
#include "version.h" /* the Makefile writes it */

void kernel_main(void)
{
    log_info("kernel", "Two of Hearts %s", VERSION);
    pc_link_init(NULL);
    log_start();
    if (platform_start_is_empty()) {
        log_info("kernel", "only the PC link starts"); /* before a test, which may look at the last line */
        pc_link_start();
        return;
    }
    kernel_start(platform_drivers);
    pc_link_start();
    log_info("kernel", "started");
    first_program_start();
}
