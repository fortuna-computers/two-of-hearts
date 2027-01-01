/* For Andre to try base2h's threads: three count at the same time, each at its own speed, and add to one sum with a lock.
 * Then "all done" and 0, or what failed and 1. Also run by test/user/library.py. */
#include "base2h/base2h.h"
#include "res2h/res2h.h"
#include "say.h"

#define THREADS 3

static Block *lock;
static int sum;

typedef struct {
    const char *name;
    int until;
    uint32_t pause_ms;
    int number;
} Counter;

static void count(void *data)
{
    const Counter *c = data;

    for (int i = 1; i <= c->until; i++) {
        res2h_wait(NULL, 0, c->pause_ms); /* a sleep */
        say("%s: %d\n", c->name, i);
        if (res2h_lock(HANDLE(lock), FOREVER, NULL) != OK)
            return;
        sum = sum + i;
        res2h_unlock(HANDLE(lock));
    }
}

static int failed(const char *what, Error error)
{
    say("failed: %s: %s\n", what, res2h_error_text(error));
    return 1;
}

int main(void)
{
    static Counter counters[THREADS] = {
        { .name = "fast", .until = 10, .pause_ms = 200 },
        { .name = "        middle", .until = 5, .pause_ms = 400 },
        { .name = "                  slow", .until = 2, .pause_ms = 1000 },
    };
    Error e = b2h_lock_create(&lock);

    if (e != OK)
        return failed("the lock", e);
    say("Three threads count for 2 seconds: to 10, to 5 and to 2.\n");
    for (int i = 0; i < THREADS; i++)
        if ((e = b2h_thread_start(count, &counters[i], &counters[i].number)) != OK)
            return failed("starting a thread", e);
    for (int i = 0; i < THREADS; i++)
        if ((e = b2h_thread_wait(counters[i].number, 5000)) != OK)
            return failed("waiting for a thread", e);
    say("The sum of all is %d; it should be 73.\n", sum);
    res2h_block_close(lock);
    say("all done\n");
    return 0;
}
