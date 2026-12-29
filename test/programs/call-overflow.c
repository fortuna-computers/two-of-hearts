/* Runs out of stack in small steps, with a call to the kernel in each one, which must answer 0. */
#include "program.h"

static __attribute__((noinline)) int go_down(int depth)
{
    if (kernel_call(CALL_RES_WAIT, 0, 0, 0, 0, 0, 0) != 0)
        return depth;
    return go_down(depth + 1) + 1;
}

int main(void)
{
    return go_down(0);
}
