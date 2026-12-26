/* Never ends, and never calls the kernel after the first time. */
#include "program.h"

int main(void)
{
    kernel_call(1, 0, 0, 0, 0, 0, 0);
    for (volatile unsigned i = 0;; i++)
        ;
}
