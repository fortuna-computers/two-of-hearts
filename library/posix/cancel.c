/* posix.1: cancelling a thread. It only acts in the calls where POSIX says that it may, and never in the middle of a
 * calculation: pthread_cancel leaves a mark and wakes the thread, which looks at the mark before and during each wait.
 *
 * A wait in a queue has the thread's own stream anyway. One for another stream gets it beside that one, but only in the
 * threads of pthread_create: a read of the main thread isn't disturbed. */
#include "start.h"
#include "threads.h"

static bool is_cancelled(const PosixThread *thread)
{
    return __atomic_load_n(&thread->cancelled, __ATOMIC_ACQUIRE);
}

/* Not while it prepares a new program, whose copy of the descriptors only this thread can give back. */
bool cancel_is_due(const PosixThread *own)
{
    return is_cancelled(own) && !own->keeps_cancel && !own->leaving && !in_new_program();
}

PUBLIC int pthread_cancel(pthread_t number)
{
    int error = 0;

    guard();

    PosixThread *thread = find_thread(number);

    if (!thread)
        error = ESRCH;
    else if (thread->adopted) /* the library has no way out of its function */
        error = ENOTSUP;
    if (!error) {
        __atomic_store_n(&thread->cancelled, true, __ATOMIC_RELEASE);
        if (!thread->finished)
            wake_thread(thread);
    }
    unguard();
    return error;
}

PUBLIC void pthread_testcancel(void)
{
    if (cancel_is_due(own_thread()))
        pthread_exit(PTHREAD_CANCELED);
}

PUBLIC int pthread_setcancelstate(int state, int *before)
{
    PosixThread *own = own_thread();

    if (state != PTHREAD_CANCEL_ENABLE && state != PTHREAD_CANCEL_DISABLE)
        return EINVAL;
    if (before)
        *before = own->keeps_cancel ? PTHREAD_CANCEL_DISABLE : PTHREAD_CANCEL_ENABLE;
    own->keeps_cancel = state == PTHREAD_CANCEL_DISABLE;
    return 0;
}

/* Only kept: both are the same. */
PUBLIC int pthread_setcanceltype(int type, int *before)
{
    PosixThread *own = own_thread();

    if (type != PTHREAD_CANCEL_DEFERRED && type != PTHREAD_CANCEL_ASYNCHRONOUS)
        return EINVAL;
    if (before)
        *before = own->is_asynchronous ? PTHREAD_CANCEL_ASYNCHRONOUS : PTHREAD_CANCEL_DEFERRED;
    own->is_asynchronous = type == PTHREAD_CANCEL_ASYNCHRONOUS;
    return 0;
}

/* ---- Cleanups: what the macros of <pthread.h> call ---- */

PUBLIC void _pthread_cleanup_push(struct __ptcb *cleanup, void (*run)(void *), void *data)
{
    PosixThread *own = own_thread();

    *cleanup = (struct __ptcb){ .__f = run, .__x = data, .__next = own->cleanups };
    own->cleanups = cleanup;
}

PUBLIC void _pthread_cleanup_pop(struct __ptcb *cleanup, int run_it)
{
    own_thread()->cleanups = cleanup->__next;
    if (run_it)
        cleanup->__f(cleanup->__x);
}

void run_cleanups(PosixThread *own)
{
    while (own->cleanups) {
        struct __ptcb *cleanup = own->cleanups;

        own->cleanups = cleanup->__next;
        cleanup->__f(cleanup->__x);
    }
}

/* ---- Waits for other things than a queue ---- */

bool can_cancel_wait(const PosixThread *own)
{
    return !is_main_thread(own) && !own->adopted && !own->keeps_cancel && !own->leaving;
}

/* The thread's stream may still have a byte of an earlier wait. Then this ends too early, and the caller looks again. */
Error wait_for_streams(PosixThread *own, Wait *waits, int count, uint32_t limit_ms)
{
    bool any = false;

    if (!can_cancel_wait(own))
        return res2h_wait(waits, count, limit_ms);
    if (cancel_is_due(own))
        return ERROR_CANCELLED;
    waits[count] = (Wait){ HANDLE(own->wake), WAIT_READ, false };

    const Error e = res2h_wait(waits, count + 1, limit_ms);

    if (e != OK)
        return e;
    if (waits[count].ready)
        forget_wakes(own);
    for (int i = 0; i < count; i++)
        any |= waits[i].ready;
    return !any && cancel_is_due(own) ? ERROR_CANCELLED : OK;
}

Error wait_for_stream(PosixThread *own, Stream *stream, WaitFor wanted, uint32_t limit_ms)
{
    return wait_for_streams(own, (Wait[2]){ { HANDLE(stream), wanted, false } }, 1, limit_ms);
}

/* Not in one of a FILE: its lock would stay taken. */
bool cancel_at_point(void)
{
    return own_thread()->at_point;
}

Error cancel_wait(Stream *stream, WaitFor wanted, uint32_t limit_ms)
{
    return wait_for_stream(own_thread(), stream, wanted, limit_ms);
}

/* Nothing is half done in a sleep, so the thread can end right here. */
Error cancel_sleep(uint32_t ms)
{
    PosixThread *own = own_thread();

    pthread_testcancel();
    if (!can_cancel_wait(own))
        return res2h_wait(NULL, 0, ms);

    Wait wake = { HANDLE(own->wake), WAIT_READ, false };
    const Error e = res2h_wait(&wake, 1, ms);

    if (e == OK)
        forget_wakes(own);
    pthread_testcancel();
    return e;
}

void cancel_point_begin(void)
{
    PosixThread *own = own_thread();

    pthread_testcancel();
    own->at_point = can_cancel_wait(own);
}

ssize_t cancel_point_end(ssize_t result)
{
    own_thread()->at_point = false;
    if (result < 0) /* what was read or written is never lost: then the next call ends the thread */
        pthread_testcancel();
    return result;
}

int failed_if_cancelled(void)
{
    return cancel_is_due(own_thread()) ? failed(ECANCELED) : 0;
}
