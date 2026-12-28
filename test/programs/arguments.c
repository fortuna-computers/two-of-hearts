/* One call with six arguments; returns whether its result arrived. */
#include <limits.h>

#include "program.h"

int main(void)
{
    return kernel_call(-7, 1, -2, LONG_MAX, -4, 0, -6) == LONG_MIN;
}
