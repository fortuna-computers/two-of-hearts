/* Exits from inside many functions. */
#include "program.h"

static __attribute__((noinline)) int go_down(volatile int depth)
{
    if (depth < 0)
        return 0; /* never: for the compiler, which sees no other way back */
    if (depth == 0)
        program_exit(-5);
    return go_down(depth - 1) + depth;
}

int main(void)
{
    return go_down(100);
}
