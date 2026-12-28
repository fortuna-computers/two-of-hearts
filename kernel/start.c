/* The start of the whole OS, for the daily build (main.c) and the test build (test/build/main.c). */
#include "driver.h"
#include "fs.h"
#include "kernel.h"
#include "kshell.h"
#include "platform.h"
#include "program.h"
#include "ramdisk.h"
#include "resolver.h"
#include "rom.h"
#include "view.h"

void kernel_start(void)
{
    resolver_init();
    programs_init();
    fs_init();
    ramdisk_init();
    rom_init();
    view_init();
    drivers_start(platform_drivers);
    fs_start();
    kshell_init();
}
