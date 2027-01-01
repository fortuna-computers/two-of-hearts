/* Uses numbers.1 and words.1, in the way that the kernel's test says. */
#include "use-libraries.h"

#include "../libraries/numbers.h"
#include "../libraries/words.h"

#define NEED(condition)      \
    do {                     \
        if (!(condition))    \
            return __LINE__; \
    } while (0)

__attribute__((weak)) int in_no_library(void);

static int (*volatile next)(void) = numbers_next; /* the loader writes a library's address here */
static int *volatile value = &numbers_value;

static int twice(int number)
{
    return 2 * number;
}

static int use_all(void)
{
    NEED(numbers_order == 1 && words_order == 2);
    NEED(numbers_value == 5 && numbers_get_value() == 5);
    numbers_value = 6;
    NEED(numbers_get_value() == 6);
    *value = 5;
    NEED(numbers_value == 5 && numbers_get_value() == 5);

    int count = numbers_next();
    NEED(next() == count + 1 && words_next() == count + 2); /* one copy of numbers.1 for both */
    NEED(numbers_apply(twice, 21) == 42);
    NEED(numbers_names[2][0] == 't' && numbers_names[2][3] == '\0');
    NEED(words_first_letter(0) == 'z' && words_first_letter(1) == 'o');
    NEED(words_call(CALL_FROM_LIBRARY, 77) == 77);

    NEED(which() == 1); /* numbers.1 is named first */
    NEED(numbers_which() == 1 && words_which() == 2);
    NEED(!in_no_library);
    return 0;
}

static int use_thread(void)
{
    volatile int count = 1;

    kernel_call(CALL_THREAD, (long)numbers_add_to, (long)&count, 0, 0, 0, 0);
    NEED(count == 2);
    return 0;
}

static int use_interrupt(void)
{
    int before = numbers_interruptions();

    kernel_call(CALL_INTERRUPT, (long)numbers_interrupted, 0, 0, 0, 0, 0);
    NEED(numbers_interruptions() == before + 1);
    return 0;
}

static __attribute__((noinline)) int overflow(int number)
{
    volatile char used[1024];

    used[0] = (char)number;
    return numbers_apply(overflow, number + 1) + used[0];
}

int main(void)
{
    switch (kernel_call(CALL_WHAT, 0, 0, 0, 0, 0, 0)) {
    case USE_ALL:
        return use_all();
    case USE_NEXT:
        return numbers_next();
    case USE_THREAD:
        return use_thread();
    case USE_INTERRUPT:
        return use_interrupt();
    case USE_OWNED:
        return (int)kernel_call(CALL_OWNED, (long)numbers_next, 0, 0, 0, 0, 0);
    case USE_WRITE_OWN:
        *(volatile char *)(uintptr_t)twice = 0;
        return 0;
    case USE_WRITE_LIBRARY: /* a function that isn't used any more */
        *(volatile char *)(uintptr_t)numbers_interruptions = 0;
        return 0;
    case USE_OVERFLOW:
        return overflow(0);
    case USE_READ_BAD:
        return numbers_read((const int *)8);
    }
    return -1;
}
