/* Has a function that interrupts it and that returns as it shouldn't. */
#include "interrupt-wrong.h"
#include "program.h"

#ifdef __riscv
#include "../../platform/nano/gate.h"

#define TEXT_OF(number) #number
#define TEXT(number) TEXT_OF(number)
#define SAY_RETURNED "li a7, " TEXT(ECALL_INTERRUPT_END) "\necall\n"

static long what;
static uintptr_t address;

static void begun(void)
{
    kernel_call(WRONG_BEGUN, 0, 0, 0, 0, 0, 0);
}

/* The one that the kernel runs begins with sp at the InterruptFrame, and gives it on. */
__attribute__((used)) static void with_frame(uint32_t *frame)
{
    begun();
    if (what == WRONG_RUBBISH) {
        /* All but fcsr: a wrong way to round there would also reach the next thread of the kernel that uses
         * floating point (OPEN_QUESTIONS, 7.8.5.4.2). */
        for (int i = 0; i < FRAME_SIZE / 4; i++)
            if (i != FRAME_FCSR / 4)
                frame[i] = 0xa5a5a5a5;
    } else {
        for (int i = 0; i < 2; i++) {
            uint32_t *loop = &frame[FRAME_LOOPS / 4 + 3 * i];

            loop[0] = address;      /* start */
            loop[1] = address + 16; /* end */
            loop[2] = 1000000;      /* count */
        }
    }
}

__attribute__((naked)) static void on_interrupt_with_frame(void)
{
    __asm__("mv a0, sp\ntail with_frame");
}

__attribute__((naked)) static void on_interrupt_moved_sp(void)
{
    __asm__("addi sp, sp, 16\nret"); /* fcsr is then a 0 of the loops */
}

static void on_interrupt(void)
{
    begun();
    if (what == WRONG_SP)
        __asm__ volatile("mv sp, %0\n" SAY_RETURNED : : "r"(address));
    if (what == WRONG_GIVES_AGAIN)
        kernel_call(WRONG_SET, (long)on_interrupt, 0, 0, 0, 0, 0);
    if (what == WRONG_TAKES_BACK)
        kernel_call(WRONG_SET, 0, 0, 0, 0, 0, 0);
}

int main(void)
{
    void (*function)(void) = on_interrupt;

    what = kernel_call(WRONG_WHAT, 0, 0, 0, 0, 0, 0);
    address = (uintptr_t)kernel_call(WRONG_WHERE, 0, 0, 0, 0, 0, 0);
    if (what == WRONG_ALONE)
        __asm__ volatile(SAY_RETURNED : : : "a7");
    if (what == WRONG_RUBBISH || what == WRONG_LOOPS)
        function = on_interrupt_with_frame;
    if (what == WRONG_MOVED_SP)
        function = on_interrupt_moved_sp;
    kernel_call(WRONG_SET, (long)function, 0, 0, 0, 0, 0);
    while (!kernel_call(WRONG_TURN, 0, 0, 0, 0, 0, 0))
        for (volatile int i = 0; i < 10000; i++)
            ;
    return WRONG_RESULT;
}
#else
int main(void)
{
    return 0;
}
#endif
