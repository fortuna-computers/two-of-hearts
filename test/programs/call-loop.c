/* Calls the kernel for ever. */
#include "program.h"

int main(void)
{
    for (;;)
        kernel_call(1, 0, 0, 0, 0, 0, 0);
}
