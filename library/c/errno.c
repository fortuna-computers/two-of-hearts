/* Where errno is: each thread has its own, found by the thread's number. */
#include <errno.h>

#include "atomic.h"
#include "calls.h"
#include "features.h"

#define MAIN_THREAD 1
#define PLACES 64

static struct {
    volatile int thread; /* 0: free */
    int number;
} places[PLACES];

/* That of this thread; or else a free one, or that of the lowest number, which is the oldest thread: numbers aren't
 * used again. */
static int find_place(int thread)
{
    int lowest = 0;

    for (int i = 0; i < PLACES; i++) {
        if (places[i].thread == thread)
            return i;
        if (places[i].thread < places[lowest].thread)
            lowest = i;
    }
    return lowest;
}

int *__errno_location(void)
{
    static int of_main;
    int thread = thread_number();

    if (thread == MAIN_THREAD)
        return &of_main;
    for (;;) {
        int i = find_place(thread), before = places[i].thread;

        if (before == thread)
            return &places[i].number;
        if (before < thread && a_cas(&places[i].thread, before, thread) == before) {
            places[i].number = 0;
            return &places[i].number;
        }
    }
}

weak_alias(__errno_location, ___errno_location);
