/* Calls the kernel until the answer is 0, without anything else. */
#include "program.h"

int main(void)
{
    while (kernel_call(1, 0, 0, 0, 0, 0, 0) != 0)
        ;
    return 0;
}
