#include "kernel.h"
#include "log.h"
#include "version.h" /* the Makefile writes it */

void kernel_main(void)
{
    log_info("kernel", "Two of Hearts %s", VERSION);
    log_info("kernel", "started");
}
