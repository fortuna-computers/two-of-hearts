/* Calculates with floating point, and crashes with the numbers still in the registers. */
#include "program.h"

int main(void)
{
    float fraction = 1;

    for (long i = kernel_call(0, 0, 0, 0, 0, 0, 0); i > 0; i--)
        fraction = fraction / 2 + 3;
    *(volatile float *)8 = fraction;
    return 0;
}
