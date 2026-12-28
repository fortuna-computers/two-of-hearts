/* Asks the kernel how many bytes of stack to take, until the answer is 0. If the
 * next answer isn't 0, writes 16 bytes that start so far below sp. Then stays there for ever. The kernel gets sp, on the board. */
#include "program.h"

static size_t stack_pointer(void)
{
    size_t sp = 0;

#ifdef __riscv
    __asm__ volatile("mv %0, sp" : "=r"(sp));
#endif
    return sp;
}

int main(void)
{
    long size;

    while ((size = kernel_call(1, (long)stack_pointer(), 0, 0, 0, 0, 0)) > 0) {
        volatile char *used = __builtin_alloca((size_t)size);
        used[0] = 1;
    }
    size = kernel_call(2, (long)stack_pointer(), 0, 0, 0, 0, 0);
    volatile char *below = (volatile char *)(stack_pointer() - (size_t)size);
    for (int i = 0; size > 0 && i < 16; i++)
        below[i] = 1;
    for (;;)
        ;
}
