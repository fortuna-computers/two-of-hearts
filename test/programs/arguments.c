/* One call with six arguments; returns whether its result arrived. */
#include "program.h"

int main(void)
{
    return kernel_call(-7, 1, -2, 3000000000, -4, 0, -6) == -3000000000;
}
