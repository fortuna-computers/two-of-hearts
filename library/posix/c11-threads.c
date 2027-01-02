/* posix.1: the threads of C11, each function on that of pthread.h. */
#include "threads.h"

#include <stdlib.h>
#include <threads.h>

static pthread_mutex_t *mutex_of(mtx_t *mutex)
{
    return (pthread_mutex_t *)mutex;
}

static pthread_cond_t *condition_of(cnd_t *condition)
{
    return (pthread_cond_t *)condition;
}

_Static_assert(sizeof(mtx_t) == sizeof(pthread_mutex_t) && sizeof(cnd_t) == sizeof(pthread_cond_t) &&
               sizeof(once_flag) == sizeof(pthread_once_t), "not the same");

static int result(int error)
{
    switch (error) {
    case 0: return thrd_success;
    case EBUSY: return thrd_busy;
    case ETIMEDOUT: return thrd_timedout;
    case EAGAIN: /* of pthread_create */
    case ENOMEM: return thrd_nomem;
    default: return thrd_error;
    }
}

/* ---- Threads ---- */

/* What the thread gives is a number here, and not a pointer. */
typedef struct {
    thrd_start_t run;
    void *data;
} Start;

static void *run_it(void *data)
{
    const Start start = *(Start *)data;

    free(data);
    return (void *)(intptr_t)start.run(start.data);
}

PUBLIC int thrd_create(thrd_t *thread, thrd_start_t run, void *data)
{
    Start *start = malloc(sizeof *start);

    if (!start)
        return thrd_nomem;
    *start = (Start){ run, data };

    const int error = pthread_create(thread, NULL, run_it, start);

    if (error)
        free(start);
    return result(error);
}

PUBLIC _Noreturn void thrd_exit(int value)
{
    pthread_exit((void *)(intptr_t)value);
}

PUBLIC int thrd_join(thrd_t thread, int *value)
{
    void *given;
    const int error = pthread_join(thread, &given);

    if (!error && value)
        *value = (int)(intptr_t)given;
    return result(error);
}

PUBLIC int thrd_detach(thrd_t thread)
{
    return result(pthread_detach(thread));
}

PUBLIC thrd_t thrd_current(void)
{
    return pthread_self();
}

PUBLIC int (thrd_equal)(thrd_t one, thrd_t other)
{
    return one == other;
}

/* -1: a signal's function ended it. Another number under 0: another error. */
PUBLIC int thrd_sleep(const struct timespec *time, struct timespec *left)
{
    const int error = clock_nanosleep(CLOCK_REALTIME, 0, time, left);

    return error == 0 ? 0 : error == EINTR ? -1 : -2;
}

PUBLIC void thrd_yield(void)
{
    sched_yield();
}

PUBLIC void call_once(once_flag *flag, void (*run)(void))
{
    pthread_once(flag, run);
}

/* ---- Mutexes ---- */

PUBLIC int mtx_init(mtx_t *mutex, int kind)
{
    pthread_mutexattr_t attributes;

    if (kind & ~(mtx_recursive | mtx_timed)) /* mtx_plain is 0, and each can have a limit */
        return thrd_error;
    pthread_mutexattr_init(&attributes);
    pthread_mutexattr_settype(&attributes, kind & mtx_recursive ? PTHREAD_MUTEX_RECURSIVE : PTHREAD_MUTEX_NORMAL);
    return result(pthread_mutex_init(mutex_of(mutex), &attributes));
}

PUBLIC void mtx_destroy(mtx_t *mutex)
{
    pthread_mutex_destroy(mutex_of(mutex));
}

PUBLIC int mtx_lock(mtx_t *mutex)
{
    return result(pthread_mutex_lock(mutex_of(mutex)));
}

PUBLIC int mtx_timedlock(mtx_t *restrict mutex, const struct timespec *restrict time)
{
    return result(pthread_mutex_timedlock(mutex_of(mutex), time));
}

PUBLIC int mtx_trylock(mtx_t *mutex)
{
    return result(pthread_mutex_trylock(mutex_of(mutex)));
}

PUBLIC int mtx_unlock(mtx_t *mutex)
{
    return result(pthread_mutex_unlock(mutex_of(mutex)));
}

/* ---- Conditions ---- */

PUBLIC int cnd_init(cnd_t *condition)
{
    return result(pthread_cond_init(condition_of(condition), NULL));
}

PUBLIC void cnd_destroy(cnd_t *condition)
{
    pthread_cond_destroy(condition_of(condition));
}

PUBLIC int cnd_signal(cnd_t *condition)
{
    return result(pthread_cond_signal(condition_of(condition)));
}

PUBLIC int cnd_broadcast(cnd_t *condition)
{
    return result(pthread_cond_broadcast(condition_of(condition)));
}

PUBLIC int cnd_wait(cnd_t *condition, mtx_t *mutex)
{
    return result(pthread_cond_wait(condition_of(condition), mutex_of(mutex)));
}

PUBLIC int cnd_timedwait(cnd_t *restrict condition, mtx_t *restrict mutex, const struct timespec *restrict time)
{
    return result(pthread_cond_timedwait(condition_of(condition), mutex_of(mutex), time));
}

/* ---- Values of each thread ---- */

PUBLIC int tss_create(tss_t *key, tss_dtor_t destructor)
{
    return result(pthread_key_create(key, destructor));
}

PUBLIC void tss_delete(tss_t key)
{
    pthread_key_delete(key);
}

PUBLIC int tss_set(tss_t key, void *value)
{
    return result(pthread_setspecific(key, value));
}

PUBLIC void *tss_get(tss_t key)
{
    return pthread_getspecific(key);
}
