#include "numbers.h"

#include "../programs/use-libraries.h"

#define EXPORT __attribute__((visibility("default")))

EXPORT int numbers_value = 5;
EXPORT const char *const numbers_names[3] = { "zero", "one", "two" };
EXPORT int numbers_order;

static int count;
static volatile int interruptions;

EXPORT int numbers_next(void)
{
    return ++count;
}

EXPORT int numbers_get_value(void)
{
    return numbers_value;
}

EXPORT int numbers_apply(int (*function)(int), int number)
{
    return function(number);
}

EXPORT int numbers_read(const int *from)
{
    return *(const volatile int *)from;
}

EXPORT int which(void)
{
    return 1;
}

EXPORT int numbers_which(void)
{
    return which();
}

EXPORT void numbers_add_to(void *count_of)
{
    ++*(int *)count_of;
}

EXPORT void numbers_interrupted(void)
{
    interruptions++;
}

EXPORT int numbers_interruptions(void)
{
    return interruptions;
}

EXPORT int library_entry(Gate *gate, const void *start)
{
    numbers_order = 1;
    if (gate(CALL_ENTRY, 1, (long)start, 0, 0, 0, 0))
        *(volatile int *)8 = 0;
    return 0;
}
