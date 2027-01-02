/* posix.1: threads, for its own code. Full description: doc/internals/posix.md */
#ifndef POSIX_THREADS_H
#define POSIX_THREADS_H

#include <pthread.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>

#include "posix.h"
#include "signals.h"

#define THREADS_MOST 64 /* at once, with the main one */
#define THREAD_NAME_SIZE 16
#define STACK_USUAL (64 * 1024)
#define STACK_LEAST 4096          /* the kernel's two limits */
#define STACK_MOST (1024 * 1024)

typedef struct PosixThread PosixThread;
typedef struct Waiter Waiter;

/* ---- Waiting: thread-wait.c ---- */

/* Those that wait for one thing, in the order in which they came. All zeros: nobody. */
typedef struct {
    Waiter *first, *last;
} Queue;

/* One wait, in the stack of who waits. Of the same thread there may be two, if the function of a signal waits too. */
struct Waiter {
    PosixThread *thread;
    Queue *queue;
    Waiter *next;
    int woken; /* the last thing that others touch here */
};

/* The one lock of all queues and records of threads, held only for a moment: never in a wait, nor in malloc. A signal's
 * function waits while the main thread has it, so it may wake others. */
void guard(void);
void unguard(void);

/* The moment when a wait ends. */
typedef struct {
    clockid_t clock; /* CLOCK_REALTIME, which then follows a change of the date, or CLOCK_MONOTONIC */
    int64_t end_us;
} Until;

/* false: it isn't a time. */
bool until_time(Until *until, clockid_t clock, const struct timespec *time);

/* The thread that calls, with what it needs to wait, which pthread_create has made. Before the guard. */
PosixThread *ready_to_wait(void);

/* Makes that. false: no memory. */
bool make_wake(PosixThread *thread);

/* These with the guard. */
void enter_queue(Waiter *waiter, PosixThread *own, Queue *queue);
Waiter *take_first(Queue *queue); /* who must be woken then. NULL: nobody waits */
void wake(Waiter *waiter);        /* can be NULL */
void wake_all(Queue *queue);

/* What else may end a wait. */
enum {
    ENDS_BY_CANCEL = 1, /* ECANCELED: the caller puts all in order, and then calls pthread_testcancel */
    ENDS_BY_SIGNAL = 2, /* EINTR: a function ran since signals_begin_wait, and it had no SA_RESTART */
};

/* After enter_queue, without the guard. until NULL: no limit. 0, or an error, and then it is out of the queue. */
int wait_in_queue(Waiter *waiter, const Until *until, int ends_by);

/* How long to wait at once until then, in ms: FOREVER without a limit, and 0 when it is over. */
uint32_t piece_of(const Until *until);

/* So that the thread looks again. With the guard. It can have no stream yet, and then it doesn't wait. */
void wake_thread(PosixThread *thread);

/* What its stream has said is known: the thread, which calls, looks at everything again now. */
void forget_wakes(PosixThread *own);

/* What can't be survived, which goes in the log. */
_Noreturn void threads_give_up(const char *why);

/* ---- The threads: thread.c ---- */

/* What isn't only its own is covered by the guard. */
struct PosixThread {
    pthread_t number;  /* its place in the table, and THREADS_MOST for each time that one was given: never used again */
    int kernel_number; /* 0: no thread is on its stack */
    Stream *wake;      /* a byte in it says: look again. Kept for the next thread */
    int waits;         /* that it is in now */

    void *(*run)(void *);
    void *data, *result;
    jmp_buf *way_out; /* of pthread_exit */
    struct __ptcb *cleanups; /* the last one pushed */
    void **values;    /* of the keys; NULL: none yet */
    char name[THREAD_NAME_SIZE]; /* as of who started it, unless the program gives another */

    int host_error;   /* h_errno */

    bool adopted; /* it wasn't started by pthread_create */
    bool detached, finished;
    bool is_joined; /* somebody waits for it */

    bool cancelled;       /* by pthread_cancel: read and written whole */
    bool keeps_cancel;    /* PTHREAD_CANCEL_DISABLE */
    bool is_asynchronous; /* only kept */
    bool leaving;         /* it ends already, and isn't cancelled any more */
    bool at_point;        /* in a read or a write that may be cancelled */
    SignalBits blocked;   /* its signals. Of the main thread signal.c has them */

    Queue joining;

    char *stack; /* the lowest address, as far as known */
    size_t stack_size, guard_size;
    char *made_stack; /* of malloc, kept for the next thread; NULL: none */
    size_t made_stack_size;

    PosixThread *next; /* of those that have ended */
};

/* Before main. */
void threads_begin(void);

/* Never NULL. */
PosixThread *own_thread(void);

/* With the guard. NULL: there is none now. */
PosixThread *find_thread(pthread_t number);

/* The main thread, or one of ours, and not one of b2h_thread_start. */
bool is_main_thread(const PosixThread *thread);

/* Ends the program if the stack of this thread, which calls, has run out. */
void check_stack(const PosixThread *own);

/* A new key: no thread has a value for it. With the guard. */
void threads_forget_value(pthread_key_t key);

/* ---- Cancelling: cancel.c ---- */

/* Whether this thread, which calls, must end now. */
bool cancel_is_due(const PosixThread *own);

/* Runs those that are left, the last one first. */
void run_cleanups(PosixThread *own);

/* Whether pthread_cancel can end a wait of this thread now. Never one of the main thread, but in a queue. */
bool can_cancel_wait(const PosixThread *own);

/* Until the stream may have something, or room. Like res2h_wait, but ERROR_CANCELLED: the thread was cancelled. Of a
 * thread that can_cancel_wait says can't be, a plain wait. */
Error wait_for_stream(PosixThread *own, Stream *stream, WaitFor wanted, uint32_t limit_ms);

/* The same of several. `waits` has room for one more. OK and none of them ready: look again. */
Error wait_for_streams(PosixThread *own, Wait *waits, int count, uint32_t limit_ms);

/* The hooks of descriptors.h. */
bool cancel_at_point(void);
Error cancel_wait(Stream *stream, WaitFor wanted, uint32_t limit_ms);
Error cancel_sleep(uint32_t ms);

/* Around a read or a write: cancelled before it, or if it did nothing. Gives the result. */
void cancel_point_begin(void);
ssize_t cancel_point_end(ssize_t result);

/* After a wait in short pieces: -1 and ECANCELED if the thread must end, and otherwise 0. */
int failed_if_cancelled(void);

/* ---- Attributes: thread-attributes.c ---- */

typedef struct {
    size_t stack_size, guard_size;
    char *stack; /* NULL: the library's */
    int detached, inherits;
} ThreadAttributes;

/* NULL: the usual ones. */
ThreadAttributes attributes_of(const pthread_attr_t *given);

/* ---- Keys: thread-keys.c ---- */

/* The end of a thread: the destructors, and its values go. */
void destroy_values(PosixThread *own);

/* ---- Mutexes: mutex.c ---- */

/* Whether this thread may give it back: always, if it is of the normal kind. */
bool mutex_is_own(const pthread_mutex_t *mutex);

/* Gives it back once, with the guard. */
void mutex_give_back_guarded(pthread_mutex_t *mutex);

#endif
