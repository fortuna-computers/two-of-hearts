/* A program of several threads. The kernel's test starts them, with the addresses that main gives. */
#include "program.h"
#include "threads.h"

#ifdef __aarch64__ /* or GCC calls functions of its library, which programs don't have */
#pragma GCC target("no-outline-atomics")
#endif

static atomic_uint sum;
static int variable;

static void add(void *data)
{
    ThreadWork *work = data;
    volatile int counted = 0;
    float part = 1, fraction = (float)work->number;

    for (int i = 0; i < work->rounds; i++) {
        atomic_fetch_add(&sum, 1);
        counted++;
        if (i % 1000 < 20) {
            fraction += part;
            part /= 2;
        }
        if (i % 1000 == 500) { /* the calls of the threads get mixed too */
            kernel_call(CALL_NOTHING, 0, 0, 0, 0, 0, 0);
            fraction = (float)work->number;
            part = 1;
        }
    }
    for (; part > 0.0001f; part /= 2)
        fraction += part;
    work->counted = counted;
    work->fraction = fraction;
    kernel_call(CALL_ADDED, (long)data, 0, 0, 0, 0, 0);
}

static void loop(void *data)
{
    atomic_int *count = data;

    for (;;)
        atomic_fetch_add(count, 1);
}

static void calling_loop(void *data)
{
    atomic_int *count = data;

    for (int i = 0;; i++) {
        atomic_fetch_add(count, 1);
        if (i % 1000 == 0)
            kernel_call(CALL_NOTHING, 0, 0, 0, 0, 0, 0);
    }
}

static void crash(void *data)
{
    (void)data;
    kernel_call(CALL_NOTHING, 0, 0, 0, 0, 0, 0);
    *(volatile int *)8 = 1;
}

static int use_all_stack(int depth)
{
    volatile char used[512];

    used[0] = (char)depth;
    if (depth >= 0) /* always; without it the compiler complains */
        return use_all_stack(depth + 1) + used[0];
    return 0;
}

static void overflow(void *data)
{
    (void)data;
    use_all_stack(0);
}

static void lend(void *data)
{
    volatile int local = 5;

    (void)data;
    kernel_call(CALL_LOCAL, (long)&local, 0, 0, 0, 0, 0);
    kernel_call(CALL_VALUE, local, 0, 0, 0, 0, 0);
}

static void write(void *data)
{
    *(volatile int *)data = THREADS_WRITTEN;
}

static void tell(void *data)
{
    kernel_call(CALL_VALUE, (long)data, 0, 0, 0, 0, 0);
}

static void buffer(void *data)
{
    kernel_call(CALL_BUFFER, (long)data, 0, 0, 0, 0, 0);
}

int main(void)
{
    volatile int local = 0;
    const long functions[FUNCTION_COUNT] = {
        [FUNCTION_ADD] = (long)add,           [FUNCTION_LOOP] = (long)loop,
        [FUNCTION_CALLING_LOOP] = (long)calling_loop,
        [FUNCTION_CRASH] = (long)crash,       [FUNCTION_OVERFLOW] = (long)overflow,
        [FUNCTION_LEND] = (long)lend,         [FUNCTION_WRITE] = (long)write,
        [FUNCTION_TELL] = (long)tell,         [FUNCTION_BUFFER] = (long)buffer,
        [FUNCTION_IN_VARIABLES] = (long)&variable,
    };

    kernel_call(CALL_FUNCTIONS, (long)functions, (long)&sum, (long)&local, 0, 0, 0);
    return local;
}
