#include "kernel.h"
#include "nano.h"
#include "platform.h"

static void run_kernel(void *arg)
{
    (void)arg;
    kernel_main();
}

/* IDF calls it in a task of its own, which ends when this returns. */
void app_main(void)
{
    nano_init();
    if (!thread_create("kernel", run_kernel, NULL, 16 * 1024, PRIORITY_NORMAL))
        kernel_crash("cannot create the kernel's thread");
}
