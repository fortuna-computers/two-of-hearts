#include "words.h"

#include "../programs/use-libraries.h"
#include "numbers.h"

#define EXPORT __attribute__((visibility("default")))

EXPORT int words_order;

static Gate *gate;

EXPORT char words_first_letter(int number)
{
    return numbers_names[number][0];
}

EXPORT int words_next(void)
{
    return numbers_next();
}

EXPORT int which(void)
{
    return 2;
}

EXPORT int words_which(void)
{
    return which();
}

EXPORT long words_call(long number, long a)
{
    return gate(number, a, 0, 0, 0, 0, 0);
}

EXPORT int library_entry(Gate *kernel_gate, const void *start)
{
    gate = kernel_gate;
    words_order = numbers_order + 1;
    if (gate(CALL_ENTRY, 2, (long)start, 0, 0, 0, 0))
        *(volatile int *)8 = 0;
    return 0;
}
