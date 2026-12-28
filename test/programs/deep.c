/* Calls the kernel from deeper and deeper in its stack, until the answer is 0. Returns how deep. */
#include "program.h"

static __attribute__((noinline)) int go_down(int depth)
{
    volatile char used[256];

    used[0] = 1;
    if (kernel_call(depth, 0, 0, 0, 0, 0, 0) == 0)
        return depth;
    return go_down(depth + 1) + used[0] - 1;
}

int main(void)
{
    return go_down(1);
}
