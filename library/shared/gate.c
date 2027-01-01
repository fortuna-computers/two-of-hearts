#include "gate.h"

static Gate *gate;
static const ProcessStart *own;

/* What a library does when it starts: one that has something to do defines it. */
__attribute__((weak, visibility("hidden"))) void library_begin(void)
{
}

/* Called before main, by the start.c of the program. */
__attribute__((visibility("default"))) int library_entry(Gate *kernel_gate, const void *start)
{
    gate = kernel_gate;
    own = start;
    library_begin();
    return 0;
}

long kernel_call(long number, long a, long b, long c, long d, long e, long f)
{
    return gate(number, a, b, c, d, e, f);
}

const ProcessStart *process_own(void)
{
    return own;
}
