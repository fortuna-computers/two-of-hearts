/* Tells the kernel where its memory is, and then does what the kernel answers, at the address that it
 * answers: to see what a program can reach. */
#include "program.h"
#include "touch.h"

static volatile uint32_t variable = TOUCH_VALUE;

int main(void)
{
    volatile uint32_t local = TOUCH_VALUE;
    long operation = kernel_call(TOUCH_WHAT, (long)&variable, (long)&local, (long)main, 0, 0, 0);
    volatile uint32_t *address = (volatile uint32_t *)kernel_call(TOUCH_WHERE, 0, 0, 0, 0, 0, 0);

    switch (operation) {
    case TOUCH_READ:
        return (int)*address;
    case TOUCH_WRITE:
        *address = 1;
        return 0;
    case TOUCH_RUN:
        ((void (*)(void))(uintptr_t)address)();
        return 0;
#ifdef __riscv
    case TOUCH_MASK_INTERRUPTS:
        __asm__ volatile("csrci mstatus, 8");
        return 0;
    case TOUCH_WILD_REGISTERS: /* for ever */
        __asm__ volatile("mv sp, %0\nmv gp, %0\nmv tp, %0\n1: j 1b" : : "r"(address));
        return 0;
#endif
    }
    return (int)variable;
}
