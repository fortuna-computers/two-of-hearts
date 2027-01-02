/* posix.1: threads, from their start to their end. The stack of each is memory of this library, or of the program, so
 * that it takes none of the program's areas of memory protection. It can be used again only when the kernel has no such
 * thread any more, which is a moment after its end: until then the thread is `resting`. */
#include "threads.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../base2h/log.h"
#include "../c/locks.h"
#include "../c/thread-record.h"
#include "calls.h"
#include "signals.h"
#include "start.h"

#define KEPT_MOST 4    /* stacks for the next threads */
#define LEAVING_MS 100 /* what those that have ended may take to be gone, when there is no memory */
#define MARK_SIZE 16
#define MARK 0xa5      /* as the kernel fills a stack, so its measure of how much was used stays right */

extern char *__progname; /* begin.c */

static PosixThread main_thread = { .number = (pthread_t)THREADS_MOST, .kernel_number = MAIN_THREAD };

/* With the guard. */
static PosixThread *all[THREADS_MOST] = { &main_thread };
static unsigned given;       /* numbers */
static int others;           /* of pthread_create that haven't finished */
static Queue main_waits;     /* until there are none */
static PosixThread *resting; /* those that have ended */
static int resting_count;

void threads_begin(void)
{
    const char *top = (const char *)process_own(); /* the kernel wrote it where the stack begins */

    main_thread.stack_size = STACK_USUAL;
    main_thread.stack = (char *)(uintptr_t)(top - STACK_USUAL);
    snprintf(main_thread.name, sizeof main_thread.name, "%s", __progname);
}

bool is_main_thread(const PosixThread *thread)
{
    return thread == &main_thread;
}

/* ---- Its stack ---- */

#ifdef __riscv
static void mark_stack(const PosixThread *own)
{
    memset(own->stack, MARK, MARK_SIZE);
}

/* It can miss one: whoever goes past the mark without writing on it. */
void check_stack(const PosixThread *own)
{
    char line[60];

    if (own == &main_thread || own->adopted) /* the processor guards these */
        return;
    for (int i = 0; i < MARK_SIZE; i++)
        if ((unsigned char)own->stack[i] != MARK) {
            snprintf(line, sizeof line, "stack overflow in the thread %s", own->name);
            threads_give_up(line);
        }
}
#else
/* In the emulator a thread is on another stack, which Linux guards. This one is only as large. */
static void mark_stack(PosixThread *own)
{
    own->stack = (char *)__builtin_frame_address(0) + 512 - own->stack_size;
}

void check_stack(const PosixThread *own)
{
    (void)own;
}
#endif

/* ---- Those that have ended ---- */

static void destroy(PosixThread *thread)
{
    if (thread->wake)
        res2h_stream_close(thread->wake);
    free(thread->values); /* only of an adopted one */
    free(thread->made_stack);
    free(thread);
}

/* With the guard. */
static void rest(PosixThread *thread)
{
    if (thread == &main_thread)
        return;
    thread->next = resting;
    resting = thread;
    resting_count++;
}

/* With the guard. Whether the kernel has it no more. */
static bool is_gone(PosixThread *thread)
{
    if (thread->kernel_number && !thread_exists(thread->kernel_number))
        thread->kernel_number = 0;
    return thread->kernel_number == 0;
}

/* One that is gone, if there are more than `kept` in all, and better one with a stack of this size. NULL: none. */
static PosixThread *take_resting(int kept, size_t stack_size)
{
    PosixThread **found = NULL;

    guard();
    if (resting_count > kept)
        for (PosixThread **at = &resting; *at; at = &(*at)->next)
            if (is_gone(*at)) {
                found = at;
                if ((*at)->made_stack_size == stack_size)
                    break;
            }

    PosixThread *thread = found ? *found : NULL;

    if (thread) {
        *found = thread->next;
        resting_count--;
    }
    unguard();
    return thread;
}

static void keep_only(int count)
{
    PosixThread *thread;

    while ((thread = take_resting(count, 0)))
        destroy(thread);
}

static bool some_are_leaving(void)
{
    bool some = false;

    guard();
    for (PosixThread *t = resting; t && !some; t = t->next)
        some = !is_gone(t);
    unguard();
    return some;
}

/* ---- The table: all of these with the guard ---- */

static int place_of(pthread_t number)
{
    return (int)((uintptr_t)number % THREADS_MOST);
}

PosixThread *find_thread(pthread_t number)
{
    PosixThread *thread = all[place_of(number)];

    return thread && thread->number == number ? thread : NULL;
}

static void forget(PosixThread *thread)
{
    all[place_of(thread->number)] = NULL;
    rest(thread);
}

/* Nobody tells when one ends that isn't of pthread_create. */
static void forget_adopted(void)
{
    for (int i = 1; i < THREADS_MOST; i++)
        if (all[i] && all[i]->adopted && !thread_exists(all[i]->kernel_number))
            forget(all[i]);
}

/* false: there are 64. */
static bool give_place(PosixThread *thread)
{
    for (int tries = 0; tries < 2; tries++) {
        for (int i = 1; i < THREADS_MOST; i++)
            if (!all[i]) {
                all[i] = thread;
                thread->number = (pthread_t)(uintptr_t)((++given + 1) * THREADS_MOST + (unsigned)i);
                return true;
            }
        forget_adopted();
    }
    return false;
}

void threads_forget_value(pthread_key_t key)
{
    for (int i = 0; i < THREADS_MOST; i++)
        if (all[i] && all[i]->values)
            all[i]->values[key] = NULL;
}

/* ---- Which one am I ---- */

/* A thread of b2h_thread_start that uses this library. */
static PosixThread *adopt(void)
{
    PosixThread *own = calloc(1, sizeof *own);

    if (!own)
        threads_give_up("no memory for a thread that isn't of pthread_create");
    own->kernel_number = thread_number();
    own->adopted = own->detached = true;
    strcpy(own->name, main_thread.name);
    guard();

    const bool has_place = give_place(own);

    unguard();
    if (!has_place)
        threads_give_up("more than 64 threads");
    return own;
}

PosixThread *own_thread(void)
{
    ThreadRecord *record = thread_record();

    if (!record->posix)
        record->posix = thread_number() == MAIN_THREAD ? &main_thread : adopt();
    return record->posix;
}

PUBLIC pthread_t pthread_self(void)
{
    return own_thread()->number;
}

PUBLIC int (pthread_equal)(pthread_t one, pthread_t other)
{
    return one == other;
}

/* ---- The end of one ---- */

/* With the guard. */
static void tell_end(PosixThread *own)
{
    own->finished = true;
    wake_all(&own->joining);
    if (own->detached)
        forget(own);
}

static void finish(PosixThread *own)
{
    destroy_values(own);
    check_stack(own);
    keep_only(KEPT_MOST);
    thread_record()->posix = NULL;
    guard();
    if (--others == 0)
        wake_all(&main_waits);
    tell_end(own); /* from the unguard on, its record may be of another thread */
    unguard();
}

/* The program goes on without its main thread, and ends with the last of the others. */
static _Noreturn void leave_main(void)
{
    PosixThread *own = ready_to_wait();
    Waiter waiter;

    destroy_values(own);
    guard();
    tell_end(own);

    const bool must_wait = others > 0;

    if (must_wait)
        enter_queue(&waiter, own, &main_waits);
    unguard();
    if (must_wait)
        wait_in_queue(&waiter, NULL, 0);
    exit(0);
}

PUBLIC _Noreturn void pthread_exit(void *result)
{
    PosixThread *own = own_thread();

    if (own->adopted)
        threads_give_up("pthread_exit in a thread that isn't of pthread_create");
    own->result = result;
    own->leaving = true;
    run_cleanups(own);
    if (own == &main_thread)
        leave_main();
    longjmp(*own->way_out, 1);
}

/* ---- Starting ---- */

static void thread_main(void *data)
{
    PosixThread *const own = data;
    jmp_buf way_out;

    guard(); /* pthread_getcpuclockid in another thread waits for it */
    own->kernel_number = thread_number();
    unguard();
    own->way_out = &way_out;
    mark_stack(own);
    thread_record()->posix = own;
    if (setjmp(way_out) == 0)
        own->result = own->run(own->data);
    own->leaving = true;
    finish(own);
}

/* With its stream, and a stack of this size if it isn't 0. NULL: no memory. */
static PosixThread *new_thread(size_t stack_size)
{
    PosixThread *thread = take_resting(0, stack_size);

    if (!thread)
        thread = calloc(1, sizeof *thread);
    if (!thread)
        return NULL;
    free(thread->values);
    thread->values = NULL;
    if (thread->made_stack_size != stack_size) {
        free(thread->made_stack);
        thread->made_stack = stack_size ? aligned_alloc(16, stack_size) : NULL;
        thread->made_stack_size = thread->made_stack ? stack_size : 0;
    }
    if (thread->made_stack_size == stack_size && make_wake(thread))
        return thread;
    destroy(thread);
    return NULL;
}

/* A part of the given one, or one of ours: whole pieces of 16 bytes. */
static void choose_stack(PosixThread *thread, const ThreadAttributes *wanted)
{
    const uintptr_t start = ((uintptr_t)wanted->stack + 15) / 16 * 16;

    if (wanted->stack) {
        thread->stack = (char *)start;
        thread->stack_size = ((uintptr_t)wanted->stack + wanted->stack_size - start) / 16 * 16;
    } else {
        thread->stack = thread->made_stack;
        thread->stack_size = thread->made_stack_size;
    }
}

static size_t size_to_make(const ThreadAttributes *wanted)
{
    if (wanted->stack)
        return 0;
    return wanted->stack_size < STACK_LEAST ? STACK_LEAST : (wanted->stack_size + 15) / 16 * 16;
}

/* ENOMEM: perhaps only until others are gone. */
static int start(pthread_t *number, const ThreadAttributes *wanted, void *(*run)(void *), void *data,
                 const PosixThread *creator)
{
    PosixThread *thread = new_thread(size_to_make(wanted));

    if (!thread)
        return ENOMEM;
    *thread = (PosixThread){ .wake = thread->wake, .made_stack = thread->made_stack,
                             .made_stack_size = thread->made_stack_size, .run = run, .data = data,
                             .detached = wanted->detached, .guard_size = wanted->guard_size,
                             .blocked = signals_blocked_here() };
    choose_stack(thread, wanted);
    guard();
    strcpy(thread->name, creator->name);

    const bool has_place = give_place(thread);

    others += has_place;
    unguard();
    if (!has_place) {
        destroy(thread);
        return EAGAIN;
    }
    *number = thread->number; /* before it runs, since it may look */

    const Error e = thread_start_on(NULL, thread_main, thread, thread->stack, thread->stack_size, NULL);

    if (e == OK)
        return 0;
    guard();
    others--;
    all[place_of(thread->number)] = NULL;
    unguard();
    destroy(thread);
    return e == ERROR_NO_MEMORY ? ENOMEM : EINVAL;
}

PUBLIC int pthread_create(pthread_t *restrict number, const pthread_attr_t *restrict attributes, void *(*run)(void *),
                          void *restrict data)
{
    const ThreadAttributes wanted = attributes_of(attributes);
    const int kept_errno = errno;
    int error;

    if (in_child_lines()) /* it would be this program's */
        return EINVAL;

    PosixThread *own = own_thread();

    if (!make_wake(own)) /* so that no later wait can fail */
        return EAGAIN;
    if (own == &main_thread)
        signals_listen(); /* from now on sigaction works in every thread. If it can't, that one says so */
    for (int ms = 0; (error = start(number, &wanted, run, data, own)) == ENOMEM; ms++) {
        keep_only(0);
        if (ms == LEAVING_MS || !some_are_leaving())
            break;
        sleep_ms(1);
    }
    errno = kept_errno;
    return error == ENOMEM ? EAGAIN : error;
}

/* ---- Waiting for one ---- */

/* until NULL: no limit. */
static int join(pthread_t number, void **result, bool may_wait, const Until *until)
{
    PosixThread *own = ready_to_wait();
    Waiter waiter;
    int error = 0;

    if (number == own->number)
        return EDEADLK;
    if (may_wait)
        pthread_testcancel();
    guard();

    PosixThread *thread = find_thread(number);

    if (!thread)
        error = ESRCH;
    else if (thread->detached || thread->is_joined)
        error = EINVAL;
    else if (!thread->finished && !may_wait)
        error = EBUSY;
    if (!error && !thread->finished) {
        thread->is_joined = true; /* so it stays until we are back */
        enter_queue(&waiter, own, &thread->joining);
        unguard();
        error = wait_in_queue(&waiter, until, ENDS_BY_CANCEL);
        guard();
        thread->is_joined = false;
    }
    if (!error) {
        if (result)
            *result = thread->result;
        forget(thread);
    }
    unguard();
    if (!error)
        keep_only(KEPT_MOST);
    if (error == ECANCELED) /* another thread may still join it */
        pthread_testcancel();
    return error;
}

PUBLIC int pthread_join(pthread_t number, void **result)
{
    return join(number, result, true, NULL);
}

PUBLIC int pthread_tryjoin_np(pthread_t number, void **result)
{
    return join(number, result, false, NULL);
}

PUBLIC int pthread_timedjoin_np(pthread_t number, void **result, const struct timespec *time)
{
    Until until;

    if (time && !until_time(&until, CLOCK_REALTIME, time))
        return EINVAL;
    return join(number, result, true, time ? &until : NULL);
}

PUBLIC int pthread_detach(pthread_t number)
{
    int error = 0;

    guard();

    PosixThread *thread = find_thread(number);

    if (!thread)
        error = ESRCH;
    else if (thread->detached || thread->is_joined)
        error = EINVAL;
    else if (thread->finished)
        forget(thread);
    else
        thread->detached = true;
    unguard();
    return error;
}

/* ---- Once ---- */

enum { NOT_YET, RUNS, DONE }; /* of a pthread_once_t */

static Queue once_waits; /* for any of them */

static void end_once(pthread_once_t *once, int state)
{
    guard();
    __atomic_store_n(once, state, __ATOMIC_RELEASE);
    wake_all(&once_waits);
    unguard();
}

/* The thread ended inside of it, so the next one that comes runs it. */
static void stop_once(void *once)
{
    end_once(once, NOT_YET);
}

PUBLIC int pthread_once(pthread_once_t *once, void (*run)(void))
{

    if (__atomic_load_n(once, __ATOMIC_ACQUIRE) == DONE)
        return 0;

    PosixThread *own = ready_to_wait();

    guard();
    while (*once == RUNS) {
        Waiter waiter;

        enter_queue(&waiter, own, &once_waits);
        unguard();
        wait_in_queue(&waiter, NULL, 0);
        guard();
    }

    const bool is_ours = *once == NOT_YET;

    if (is_ours)
        *once = RUNS;
    unguard();
    if (is_ours) {
        pthread_cleanup_push(stop_once, once);
        run();
        pthread_cleanup_pop(0);
        end_once(once, DONE);
    }
    return 0;
}

/* ---- */

/* There is no fork. */
PUBLIC int pthread_atfork(void (*before)(void), void (*in_parent)(void), void (*in_child)(void))
{
    (void)before, (void)in_parent, (void)in_child;
    return 0;
}
