/* The record of each thread, which begins with its errno. On the Nano the register tp has its address, which the kernel
 * keeps for each thread, and which is 0 when one starts. In the emulator that register is Linux's, so there, and at the
 * first use, the record is found by the thread's number. */
#include <errno.h>
#include <stddef.h>

#include "atomic.h"
#include "calls.h"
#include "features.h"
#include "thread-record.h"

#define MAIN_THREAD 1
#define PLACES 64

typedef struct {
    volatile int thread; /* 0: free */
    ThreadRecord record;
} Place;

static ThreadRecord of_main;
static Place places[PLACES];

/* ---- Which threads there are ---- */

static char *add_number(char *to, int number)
{
    char digits[12];
    int count = 0;

    do
        digits[count++] = (char)('0' + number % 10);
    while (number /= 10);
    while (count)
        *to++ = digits[--count];
    return to;
}

static char *add_text(char *to, const char *text)
{
    while (*text)
        *to++ = *text++;
    return to;
}

/* Without malloc, which may be what sets errno. */
bool thread_exists(int number)
{
    char path[48];
    Database *folder;

    *add_number(add_text(add_number(add_text(path, "/proc/"), process_own()->number), "/threads/"), number) = '\0';

    const Error e = (Error)kernel_call(CALL_DB_OPEN, (long)path, OPEN_READ, (long)&folder, 0, 0, 0);

    if (e == OK)
        kernel_call(CALL_DB_CLOSE, (long)folder, 0, 0, 0, 0, 0);
    return e != ERROR_FILE_NOT_FOUND && e != ERROR_GONE;
}

/* ---- The places ---- */

/* The one of the lowest number over `after`. Numbers aren't used again, so that is the oldest thread; -1 finds the free
 * ones first. */
static Place *next_place(int after)
{
    Place *found = NULL;

    for (Place *p = places; p < places + PLACES; p++)
        if (p->thread > after && (!found || p->thread < found->thread))
            found = p;
    return found;
}

/* A free one, or that of a thread that has ended. If all 64 live, the oldest one that isn't of posix.1 loses its own, and
 * shares it from then on: posix.1 has at most 63 beside the main one. */
static Place *find_place(int *before)
{
    Place *oldest = NULL, *p;
    int number = -1;

    while ((p = next_place(number))) {
        number = p->thread;
        if (number == 0 || !thread_exists(number)) {
            *before = number;
            return p;
        }
        if (!oldest && !p->record.posix) {
            oldest = p;
            *before = number;
        }
    }
    return oldest;
}

static ThreadRecord *find_record(void)
{
    const int thread = thread_number();
    int before = 0;

    if (thread == MAIN_THREAD)
        return &of_main;
    for (Place *p = places; p < places + PLACES; p++)
        if (p->thread == thread)
            return &p->record;
    for (;;) {
        Place *p = find_place(&before);

        if (p && a_cas(&p->thread, before, thread) == before) {
            p->record = (ThreadRecord){ 0 };
            return &p->record;
        }
    }
}

#ifdef __riscv
ThreadRecord *thread_record(void)
{
    ThreadRecord *record;

    __asm__ volatile("mv %0, tp" : "=r"(record));
    if (!record) {
        record = find_record();
        __asm__ volatile("mv tp, %0" : : "r"(record));
    }
    return record;
}
#else
ThreadRecord *thread_record(void)
{
    return find_record();
}
#endif

int *__errno_location(void)
{
    return &thread_record()->error;
}

weak_alias(__errno_location, ___errno_location);
