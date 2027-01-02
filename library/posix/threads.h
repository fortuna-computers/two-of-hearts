/* posix.1: threads, for its own code. Full description: doc/internals/posix.md */
#ifndef POSIX_THREADS_H
#define POSIX_THREADS_H

#include <pthread.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>

#include "posix.h"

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

/* After enter_queue, without the guard. until NULL: no limit. 0 or ETIMEDOUT, and then it is out of the queue. */
int wait_in_queue(Waiter *waiter, const Until *until);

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
    void **values;    /* of the keys; NULL: none yet */
    char name[THREAD_NAME_SIZE]; /* as of who started it, unless the program gives another */

    bool adopted; /* it wasn't started by pthread_create */
    bool detached, finished;
    bool is_joined; /* somebody waits for it */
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

/* Ends the program if the stack of this thread, which calls, has run out. */
void check_stack(const PosixThread *own);

/* A new key: no thread has a value for it. With the guard. */
void threads_forget_value(pthread_key_t key);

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
