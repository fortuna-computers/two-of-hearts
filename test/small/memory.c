/* How much memory the idle kernel allocates, stacks included, with a card mounted. It prints
 * "allocated: N bytes" for memory.sh, which adds the static variables. */
#include <stdio.h>

#include "../pc/image.h"
#include "driver.h"
#include "fs.h"
#include "kernel.h"
#include "log.h"
#include "pc-link/pc-link.h"
#include "pc.h"

/* Without the emulator's other devices: their threads and framebuffer aren't the kernel's. */
static Driver *const drivers[] = { &disk_driver.common, NULL };

/* When two readings are the same. */
static size_t settled_free_size(void)
{
    MemInfo info;
    size_t before;

    mem_info(&info);
    do {
        before = info.free;
        thread_sleep(100);
        mem_info(&info);
    } while (info.free != before);
    return info.free;
}

void kernel_main(void)
{
    static char path[100];
    char line[60];
    MemInfo before;

    images_begin();
    run("truncate -s 40M card.img && mkfs.fat -F 32 -s 1 card.img");
    snprintf(path, sizeof path, "%s/card.img", folder);
    disk_init(path);

    mem_info(&before);
    pc_link_init(NULL); /* as kernel/main.c */
    log_start();
    kernel_start(drivers);
    pc_link_start();
    WAIT_SOON(fs_next(NULL));
    CHECK(fs_next(NULL) != NULL);
    snprintf(line, sizeof line, "allocated: %zu bytes\n", before.free - settled_free_size());
    test_print(line);

    images_end();
    test_end();
}
