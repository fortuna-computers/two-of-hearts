/* posix.1: who gets the processor. There is one policy, SCHED_OTHER, and its one priority is 0. What a program can choose
 * is the priority of all of it: setpriority, in limits.c. */
#include "threads.h"

#include <sched.h>
#include <signal.h>

#include "../c/thread-record.h"
#include "calls.h"

#define TURN_NS 1000000 /* of threads with the same priority: the kernel's tick on the Nano */

static bool is_policy(int policy)
{
    return policy == SCHED_OTHER || policy == SCHED_FIFO || policy == SCHED_RR || policy == SCHED_BATCH ||
           policy == SCHED_IDLE || policy == SCHED_DEADLINE;
}

/* 0, or a number of <errno.h>. */
static int check(int policy, int priority)
{
    if (!is_policy(policy))
        return EINVAL;
    if (policy != SCHED_OTHER)
        return ENOTSUP;
    return priority == 0 ? 0 : EINVAL;
}

static int result(int error)
{
    return error ? failed(error) : 0;
}

/* ---- Of a program ---- */

/* 0, or -1 and errno. */
static int find_program(pid_t number)
{
    if (number < 0)
        return failed(EINVAL);
    return number == 0 ? 0 : kill(number, 0);
}

PUBLIC int sched_get_priority_max(int policy)
{
    return result(check(policy, 0));
}

PUBLIC int sched_get_priority_min(int policy)
{
    return result(check(policy, 0));
}

PUBLIC int sched_getscheduler(pid_t number)
{
    return find_program(number) < 0 ? -1 : SCHED_OTHER;
}

PUBLIC int sched_setscheduler(pid_t number, int policy, const struct sched_param *wanted)
{
    const int error = check(policy, wanted->sched_priority);

    return error ? failed(error) : find_program(number);
}

PUBLIC int sched_getparam(pid_t number, struct sched_param *now)
{
    if (find_program(number) < 0)
        return -1;
    now->sched_priority = 0;
    return 0;
}

PUBLIC int sched_setparam(pid_t number, const struct sched_param *wanted)
{
    return sched_setscheduler(number, SCHED_OTHER, wanted);
}

PUBLIC int sched_rr_get_interval(pid_t number, struct timespec *turn)
{
    if (find_program(number) < 0)
        return -1;
    *turn = (struct timespec){ .tv_nsec = TURN_NS };
    return 0;
}

PUBLIC int sched_yield(void)
{
    sleep_ms(0);
    return 0;
}

/* ---- Of a thread ---- */

/* 0 or ESRCH. */
static int find(pthread_t number)
{
    guard();

    const bool is_there = find_thread(number);

    unguard();
    return is_there ? 0 : ESRCH;
}

PUBLIC int pthread_getschedparam(pthread_t number, int *restrict policy, struct sched_param *restrict now)
{
    const int error = find(number);

    if (error)
        return error;
    *policy = SCHED_OTHER;
    now->sched_priority = 0;
    return 0;
}

PUBLIC int pthread_setschedparam(pthread_t number, int policy, const struct sched_param *wanted)
{
    const int error = find(number);

    return error ? error : check(policy, wanted->sched_priority);
}

PUBLIC int pthread_setschedprio(pthread_t number, int priority)
{
    return pthread_setschedparam(number, SCHED_OTHER, &(struct sched_param){ .sched_priority = priority });
}

/* library/c/clock.c reads it. */
PUBLIC int pthread_getcpuclockid(pthread_t number, clockid_t *clock)
{
    for (;;) {
        guard();

        const PosixThread *thread = find_thread(number);
        const int kernel_number = thread ? thread->kernel_number : 0;
        const bool is_over = !thread || thread->finished;

        unguard();
        if (is_over)
            return ESRCH;
        if (kernel_number) {
            *clock = THREAD_CLOCK(kernel_number);
            return 0;
        }
        sleep_ms(1); /* it is just starting */
    }
}
