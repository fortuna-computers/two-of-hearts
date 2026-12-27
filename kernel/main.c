#include "driver.h"
#include "fs.h"
#include "kernel.h"
#include "kshell.h"
#include "log.h"
#include "pc-link/pc-link.h"
#include "program.h"
#include "ramdisk.h"
#include "rom.h"
#include "version.h" /* the Makefile writes it */

void kernel_main(void)
{
    log_info("kernel", "Two of Hearts %s", VERSION);
    programs_init();
    fs_init();
    ramdisk_init();
    rom_init();
    pc_link_init(NULL);
    drivers_start(platform_drivers);
    fs_start();
    kshell_init();
#ifndef KSHELL_OPENS_FROM_CABLE /* there, until 3.5b, closed kshell is the one that reads the cable */
    pc_link_start();
#endif
    log_info("kernel", "started");
}
