#include <stdio.h>
#include <unistd.h>

#include "kernel.h"
#include "pc.h"
#include "platform.h"

static void run_kernel(void *arg)
{
    (void)arg;
    kernel_main();
}

int main(int argc, char **argv)
{
    (void)argc;
    system_init(argv);

    if (!thread_create("kernel", run_kernel, NULL, 0, PRIORITY_NORMAL)) {
        fprintf(stderr, "cannot create the kernel's thread\n");
        return 1;
    }
    for (;;)
        pause();
}
