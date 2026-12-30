/* Calculates, waits in calls, and has a function that the kernel runs in the middle of that. The answers of its
 * calls say what it does next. */
#ifdef __riscv
#define HARDWARE_LOOPS
#endif
#include "interrupted.h"
#include "program.h"

static void *place[5]; /* for longjmp; there is no C library */
static volatile int running, times, left;

__attribute__((noinline)) static void crash_inside(void)
{
    *(volatile int *)8 = 1;
}

static void on_interrupt(void)
{
    running = running + 1;
    times = times + 1;

    Calculated c = calculate(INTERRUPT_LENGTH);
    long what = kernel_call(CALL_BEGUN, running, c.sum, fraction_of(c), 0, 0, 0);

    if (what == INTERRUPT_CRASH)
        crash_inside();
    if (what == INTERRUPT_LEAVE)
        __builtin_longjmp(place, 1);
    kernel_call(CALL_ENDING, what, 0, 0, 0, 0, 0);
    running = running - 1;
}

static void on_further_interrupt(void)
{
    Calculated c = calculate(INTERRUPT_LENGTH);

    kernel_call(CALL_FURTHER_BEGUN, 1, c.sum, fraction_of(c), 0, 0, 0);
}

static void further(void *data)
{
    Calculated c;

    (void)data;
    kernel_call(CALL_FURTHER_SET, (long)on_further_interrupt, 0, 0, 0, 0, 0);
    do
        c = calculate(LENGTH);
    while (kernel_call(CALL_FURTHER_CALCULATED, c.sum, fraction_of(c), 0, 0, 0, 0) != ORDER_FINISH);
}

/* Without a read or write of memory in the loop: with the memory checks each would need room too. */
__attribute__((noinline)) static void fill_stack(void)
{
    char *frame = __builtin_frame_address(0);
    char *lowest = (char *)kernel_call(CALL_OWNER_OF_STACK, (long)frame, 0, 0, 0, 0, 0);
    char *filled = __builtin_alloca(frame - lowest - LEFT_IN_STACK);

    for (;;)
        __asm__ volatile("" : : "r"(filled));
}

__attribute__((noinline)) static int work(void)
{
    for (;;) {
        Calculated c = calculate(LENGTH);
        long order = kernel_call(CALL_CALCULATED, c.sum, fraction_of(c), 0, 0, 0, 0);

        if (order == ORDER_FINISH)
            return times;
        if (order == ORDER_WAIT) {
            long answer = kernel_call(CALL_WAIT, 0, 0, 0, 0, 0, 0);
            kernel_call(CALL_WAITED, answer, times, 0, 0, 0, 0);
        }
        if (order == ORDER_FILL_STACK)
            fill_stack();
        if (order == ORDER_FURTHER)
            kernel_call(CALL_FURTHER, (long)further, 0, 0, 0, 0, 0);
    }
}

int main(void)
{
    running = times = left = 0;
    if (__builtin_setjmp(place)) {
        left = left + 1;
        running = 0;
        kernel_call(CALL_LEFT, left, 0, 0, 0, 0, 0);
        kernel_call(CALL_LEFT_AGAIN, 0, 0, 0, 0, 0, 0);
    }
    kernel_call(CALL_SET, (long)on_interrupt, 0, 0, 0, 0, 0);
    return work();
}
