/* base2h, the clock, random bytes and the log, by a program that uses the library: test/kernel/library-base2h.c starts
 * it. The first argument is a letter that says which. Returns 0, or the line of the first thing that wasn't as it
 * should, which it also logs. */
#include <string.h>

#include "base2h/base2h.h"
#include "program.h"

#define NEED(condition)            \
    do {                           \
        if (!(condition))          \
            return fail(__LINE__); \
    } while (0)

#define SECOND  INT64_C(1000000)
#define THREADS 4

static int fail(int line)
{
    char text[] = "failed in line 0000";

    for (int i = 0, rest = line; i < 4; i++, rest /= 10)
        text[sizeof text - 2 - i] = (char)('0' + rest % 10);
    LOG(text);
    return line;
}

/* The time is near the expected one, and the uptime went on. */
static bool set_to(int64_t time, int64_t *uptime)
{
    int64_t now, up;

    if (b2h_clock_set(time) != OK || b2h_clock_get(&now) != OK || b2h_clock_uptime(&up) != OK)
        return false;
    if (now < time || now > time + 5 * SECOND || up < *uptime || up > *uptime + 5 * SECOND)
        return false;
    *uptime = up;
    return true;
}

static int time_set(void)
{
    static const int64_t wrong[] = { -1, INT64_C(253402300800) * SECOND, INT64_MIN, INT64_MAX };
    int64_t before, start, up, now;

    NEED(b2h_clock_get(&before) == OK && b2h_clock_uptime(&start) == OK);
    up = start;
    NEED(set_to(INT64_C(1000000000) * SECOND, &up));
    NEED(set_to(INT64_C(2000000000) * SECOND, &up));
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++)
        NEED(b2h_clock_set(wrong[i]) == ERROR_BAD_REQUEST);
    NEED(b2h_clock_get(&now) == OK && now >= INT64_C(2000000000) * SECOND);
    NEED(set_to(before + (up - start), &up)); /* as it was */
    return 0;
}

static int finished, wrong_threads;

/* The first uses of the clock, all at once. */
static void watch_uptime(void *data)
{
    int64_t last = 0, now = 0;

    (void)data;
    for (int i = 0; i < 200; i++) {
        if (b2h_clock_uptime(&now) != OK || now < last || now <= 0)
            __atomic_store_n(&wrong_threads, 1, __ATOMIC_SEQ_CST);
        last = now;
    }
    __atomic_add_fetch(&finished, 1, __ATOMIC_SEQ_CST);
}

static int uptime_of_threads(void)
{
    int number;

    LOG("");
    for (int i = 0; i < THREADS; i++)
        NEED(thread_start("watch", watch_uptime, NULL, 0, &number) == OK);
    while (__atomic_load_n(&finished, __ATOMIC_SEQ_CST) < THREADS)
        sleep_ms(1);
    NEED(!__atomic_load_n(&wrong_threads, __ATOMIC_SEQ_CST));
    return 0;
}

static int random_bytes_of_sizes(void)
{
    static unsigned char first[10001], second[10001];

    first[0] = first[1] = '#';
    NEED(b2h_random(first, 0) == OK && first[0] == '#');
    NEED(b2h_random(first, 1) == OK && first[1] == '#');
    first[10000] = '#';
    NEED(b2h_random(first, 10000) == OK && first[10000] == '#');
    NEED(b2h_random(second, 10000) == OK && memcmp(first, second, 10000) != 0);
    NEED(memcmp(first + 9984, second + 9984, 16) != 0); /* the end was filled too */
    return 0;
}

static int log_texts(void)
{
    static char line[301];

    memset(line, 'L', sizeof line - 1);
    memcpy(line + sizeof line - 4, "END", 3);
    NEED(b2h_log("") == OK);
    NEED(b2h_log("small: one line") == OK);
    NEED(b2h_log("small: first of two\nsmall: second of two\n") == OK);
    NEED(b2h_log(line) == OK);
    return 0;
}

/* For the time: 'u' asks for the uptime 1000 times, and 'n' does nothing. */
static int timed(char what)
{
    int64_t now;

    NEED(b2h_clock_uptime(&now) == OK); /* the first one opens it */
    for (int i = 0; what == 'u' && i < 1000; i++)
        NEED(b2h_clock_uptime(&now) == OK);
    return 0;
}

int main(int count, char **args)
{
    if (count < 2)
        return -1;
    switch (args[1][0]) {
    case 'c': return time_set();
    case 'u': return uptime_of_threads();
    case 'r': return random_bytes_of_sizes();
    case 'l': return log_texts();
    case 'h': return timed(args[2][0]);
    }
    return -1;
}
