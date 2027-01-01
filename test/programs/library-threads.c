/* base2h, threads and locks, by a program that uses the library: test/kernel/library-threads.c starts it. The first
 * argument is a letter that says which, the second how many times. Returns 0, or the line of the first thing that wasn't
 * as it should, which it also logs. */
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "program.h"
#include "res2h/res2h.h"

#define THREADS 4
#define MOST 100   /* more than a program can have */
#define SOON 20000 /* a limit that only an error reaches */

#define NEED(condition)            \
    do {                           \
        if (!(condition))          \
            return fail(__LINE__); \
    } while (0)

static int fail(int line)
{
    char text[] = "failed in line 0000";

    for (int i = 0, rest = line; i < 4; i++, rest /= 10)
        text[sizeof text - 2 - i] = (char)('0' + rest % 10);
    LOG(text);
    return line;
}

/* ---- A door, for threads that wait until they may end ---- */

static Block *door;

static bool close_door(void)
{
    return res2h_lock(HANDLE(door), SOON, NULL) == OK;
}

static bool open_door(void)
{
    return res2h_unlock(HANDLE(door)) == OK;
}

static void pass_door(void *unused)
{
    (void)unused;
    if (close_door())
        open_door();
}

/* ---- Starting and waiting ---- */

typedef struct {
    int number;
    bool right;
} Own;

static void look_at_number(void *data)
{
    Own *own = data;

    own->right = own->number == thread_number();
}

static void do_nothing(void *unused)
{
    (void)unused;
}

static int start_and_wait(int times)
{
    int a, b;

    NEED(b2h_thread_start(NULL, NULL, &a) == ERROR_BAD_REQUEST);
    NEED(b2h_thread_wait(thread_number(), FOREVER) == ERROR_BAD_REQUEST);
    NEED(b2h_thread_wait(0, FOREVER) == ERROR_NOT_FOUND && b2h_thread_wait(-1, 0) == ERROR_NOT_FOUND);
    NEED(b2h_thread_wait(1000000, SOON) == ERROR_NOT_FOUND);

    /* Before the end, with limits. */
    NEED(close_door() && b2h_thread_start(pass_door, NULL, &a) == OK && a > 1);
    NEED(b2h_thread_wait(a, 0) == ERROR_TIME_LIMIT && b2h_thread_wait(a, 30) == ERROR_TIME_LIMIT);
    NEED(open_door() && b2h_thread_wait(a, FOREVER) == OK);
    NEED(b2h_thread_wait(a, 0) == ERROR_NOT_FOUND && b2h_thread_wait(a, FOREVER) == ERROR_NOT_FOUND);

    /* After it, and in another order. */
    NEED(b2h_thread_start(do_nothing, NULL, &a) == OK && b2h_thread_start(do_nothing, NULL, &b) == OK && b > a);
    sleep_ms(50);
    NEED(b2h_thread_wait(b, 0) == OK && b2h_thread_wait(a, 0) == OK);

    /* One that nobody waits for, and one started without the library. */
    NEED(b2h_thread_start(do_nothing, NULL, NULL) == OK);
    sleep_ms(50);
    NEED(thread_start("other", do_nothing, NULL, 0, &a) == OK && b2h_thread_wait(a, SOON) == ERROR_NOT_FOUND);

    for (int i = 0; i < times; i++) {
        Own own = { 0 };

        NEED(b2h_thread_start(look_at_number, &own, &own.number) == OK);
        NEED(b2h_thread_wait(own.number, SOON) == OK && own.right);
    }
    return 0;
}

/* ---- Several that wait for the same one ---- */

typedef struct {
    int number;
    Error error;
} Waiting;

static void wait_for_it(void *data)
{
    Waiting *w = data;

    w->error = b2h_thread_wait(w->number, SOON);
}

static int same_one(int times)
{
    for (int round = 0; round < times; round++) {
        Waiting w[THREADS] = { 0 };
        int numbers[THREADS], target, got = 0;

        NEED(close_door() && b2h_thread_start(pass_door, NULL, &target) == OK);
        for (int i = 0; i < THREADS; i++) {
            w[i].number = target;
            NEED(b2h_thread_start(wait_for_it, &w[i], &numbers[i]) == OK);
        }
        sleep_ms((uint32_t)(round % 4) * 5);
        NEED(open_door());
        for (int i = 0; i < THREADS; i++) {
            NEED(b2h_thread_wait(numbers[i], SOON) == OK);
            NEED(w[i].error == OK || w[i].error == ERROR_NOT_FOUND);
            got += w[i].error == OK;
        }
        NEED(got == 1);
    }
    return 0;
}

/* ---- One inside another ---- */

static void start_another(void *data)
{
    int *depth = data, left = --*depth, number;
    bool right = b2h_thread_wait(1, 0) == ERROR_NOT_FOUND && /* the main thread */
                 b2h_thread_wait(thread_number(), 0) == ERROR_BAD_REQUEST;

    if (left > 0)
        right = right && b2h_thread_start(start_another, depth, &number) == OK && b2h_thread_wait(number, SOON) == OK;
    if (!right)
        *depth = -1000;
}

static int inside_another(void)
{
    int depth = 3, number;

    NEED(b2h_thread_start(start_another, &depth, &number) == OK && b2h_thread_wait(number, SOON) == OK);
    NEED(depth == 0);
    return 0;
}

/* ---- As many as fit ---- */

static void log_count(int count)
{
    char text[] = "00 threads beside the main one";

    text[0] = (char)('0' + count / 10);
    text[1] = (char)('0' + count % 10);
    LOG(text);
}

static int as_many_as_fit(int times, int least)
{
    static int numbers[MOST];
    int count = 0;
    Error e;

    NEED(close_door());
    while ((e = b2h_thread_start(pass_door, NULL, &numbers[count])) == OK)
        NEED(++count < MOST);
    NEED(e == ERROR_NO_MEMORY);
    log_count(count);
    NEED(count >= least);
    for (int round = 0; round < times; round++) {
        NEED(open_door());
        for (int i = 0; i < count; i++)
            NEED(b2h_thread_wait(numbers[i], SOON) == OK);
        NEED(close_door());
        for (int i = 0; i < count; i++) /* the stacks of the last ones may not be back yet */
            NEED(b2h_thread_start(pass_door, NULL, &numbers[i]) == OK);
    }
    NEED(open_door());
    for (int i = 0; i < count; i++)
        NEED(b2h_thread_wait(numbers[i], SOON) == OK);
    return 0;
}

/* ---- Locks ---- */

typedef struct {
    Block *lock;
    int times, sum;
} Counting;

static void count_up(void *data)
{
    Counting *c = data;

    for (int i = 0; i < c->times; i++) {
        if (res2h_lock(HANDLE(c->lock), SOON, NULL) != OK)
            return;
        c->sum = c->sum + 1;
        res2h_unlock(HANDLE(c->lock));
    }
}

static int count_together(int times)
{
    Counting c = { .times = times };
    int numbers[THREADS];

    NEED(b2h_lock_create(&c.lock) == OK);
    for (int i = 0; i < THREADS; i++)
        NEED(b2h_thread_start(count_up, &c, &numbers[i]) == OK);
    for (int i = 0; i < THREADS; i++)
        NEED(b2h_thread_wait(numbers[i], FOREVER) == OK);
    NEED(c.sum == THREADS * times && res2h_block_close(c.lock) == OK);
    return 0;
}

static void take_and_end(void *lock)
{
    res2h_lock(HANDLE((Block *)lock), SOON, NULL);
}

static int ends_with_it(void)
{
    Block *lock, *other;
    bool died;
    int number;

    NEED(b2h_lock_create(&lock) == OK && b2h_lock_create(&other) == OK);
    NEED(b2h_thread_start(take_and_end, lock, &number) == OK && b2h_thread_wait(number, SOON) == OK);
    NEED(res2h_lock(HANDLE(lock), SOON, &died) == OK && died);
    NEED(res2h_lock(HANDLE(other), 0, &died) == OK && !died); /* each is its own */
    NEED(res2h_unlock(HANDLE(other)) == OK && res2h_unlock(HANDLE(lock)) == OK);
    NEED(res2h_lock(HANDLE(lock), 0, &died) == OK && !died && res2h_unlock(HANDLE(lock)) == OK);
    NEED(res2h_block_close(lock) == OK && res2h_block_close(other) == OK);
    return 0;
}

static void create_locks(void *data)
{
    bool *right = data;
    Block *lock;

    for (int i = 0; i < 10; i++)
        if (b2h_lock_create(&lock) != OK || res2h_block_close(lock) != OK)
            return;
    *right = true;
}

/* Several that create one at once, and nothing stays in `shared`. */
static int nothing_left(void)
{
    char path[40] = "/proc/", digits[12];
    size_t at = sizeof digits - 1;
    bool right[THREADS] = { false };
    int numbers[THREADS];
    B2hFolder *shared;
    B2hFileInfo item;

    for (int i = 0; i < THREADS; i++)
        NEED(b2h_thread_start(create_locks, &right[i], &numbers[i]) == OK);
    for (int i = 0; i < THREADS; i++)
        NEED(b2h_thread_wait(numbers[i], SOON) == OK && right[i]);

    digits[at] = '\0';
    for (int rest = process_own()->number; rest > 0; rest /= 10)
        digits[--at] = (char)('0' + rest % 10);
    strcat(strcat(path, digits + at), "/shared");
    NEED(b2h_folder_open(path, &shared) == OK && b2h_folder_next(shared, &item) == ERROR_KEYS_END);
    b2h_folder_close(shared);
    return 0;
}

/* ---- errno ---- */

static void keep_errno(void *data)
{
    int *value = data, mine = *value;
    bool right = errno == 0;

    errno = mine;
    pass_door(NULL);
    *value = right && errno == mine ? 0 : -1;
}

static int errno_of_each(void)
{
    int values[THREADS], numbers[THREADS];

    errno = 77;
    NEED(close_door());
    for (int i = 0; i < THREADS; i++) {
        values[i] = i + 1;
        NEED(b2h_thread_start(keep_errno, &values[i], &numbers[i]) == OK);
    }
    sleep_ms(20);
    NEED(open_door());
    for (int i = 0; i < THREADS; i++)
        NEED(b2h_thread_wait(numbers[i], SOON) == OK && values[i] == 0);
    NEED(errno == 77);
    return 0;
}

int main(int count, char **args)
{
    if (count < 3)
        return -1;

    int times = atoi(args[2]);

    NEED(b2h_lock_create(&door) == OK);
    switch (args[1][0]) {
    case 'w': return start_and_wait(times);
    case 's': return same_one(times);
    case 'i': return inside_another();
    case 'm': return as_many_as_fit(times, atoi(args[3]));
    case 'c': return count_together(times);
    case 'd': return ends_with_it();
    case 'n': return nothing_left();
    case 'e': return errno_of_each();
    }
    return -1;
}
