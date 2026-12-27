/* Never ends, and never calls the kernel after the first time. */
#include "program.h"

int main(void)
{
    volatile unsigned count = 0;

    sleep_ms(0);
    for (;;)
        count = count + 1;
}
