#include "kernel.h"
#include "platform.h"

void kernel_main(void)
{
    static const char text[] = "Two of Hearts\n";

    console_write(text, sizeof text - 1);
}
