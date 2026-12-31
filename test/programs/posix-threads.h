/* The trial of POSIX's threads (8.7): a small library that makes them with the calls that the kernel has, for
 * posix-threads.c and posix-threads-other.c only. Names and errors are POSIX's; times are counted since the start of the
 * computer (clock_now), and threads_init comes first in main.
 *
 * All waiting is one thing: a queue in the program's memory, and a stream for each thread, which a byte wakes. */
#ifndef POSIX_THREADS_H
#define POSIX_THREADS_H

#include "resources.h"

#include <stdatomic.h>

#ifdef __aarch64__ /* or GCC calls functions of its library, which programs don't have */
#pragma GCC target("no-outline-atomics")
#endif

#define NOINLINE __attribute__((noinline))

#define SLOTS 64 /* threads at once, with the main one */
#define KEYS 16
#define NAMED_SEMAPHORES 8
#define NO_LIMIT (-1) /* in place of a moment */
#define LEAVING_MS 100 /* how long a thread that has ended may still take its memory */

enum {
    EPERM = 1, ENOENT = 2, ESRCH = 3, EINTR = 4, EIO = 5, EAGAIN = 11, ENOMEM = 12, EBUSY = 16, EEXIST = 17,
    EINVAL = 22, EDEADLK = 35, EOVERFLOW = 75, ETIMEDOUT = 110, ECANCELED = 125,
};

typedef struct Slot Slot;

/* Those that wait for one thing, in the order in which they came. Zeros: nobody. */
typedef struct {
    Slot *first, *last;
} Queue;

typedef struct Cleanup Cleanup;
struct Cleanup {
    void (*run)(void *);
    void *data;
    Cleanup *next;
};

typedef unsigned pthread_t; /* the slot, plus SLOTS for each time that it was used: 0 is never one */

/* A thread. What isn't only its own is covered by the guard. */
struct Slot {
    pthread_t number; /* 0: free */
    atomic_uintptr_t top; /* above all that it has in its stack; 0: it doesn't run */
    void *(*run)(void *);
    void *data, *result;
    void *way_out[5]; /* of __builtin_setjmp */
    int error; /* its errno */
    void *values[KEYS];
    Cleanup *cleanups;
    bool leaving; /* it isn't cancelled any more */

    Stream *wake; /* made when it first waits, and kept for the next thread here */
    Queue *queue; /* where it waits; NULL: nowhere, or somebody has already taken it out to wake it */
    Slot *next;
    bool can_cancel; /* this wait in a queue */
    bool in_stream;  /* it waits for a stream, and for its own beside it */
    atomic_bool cancelled;
    bool finished, detached;
    Queue joining;
};

static struct {
    Slot slots[SLOTS]; /* the first is the main thread's */
    Block *guard; /* its lock covers the queues and the slots */
    Database *clock;
    char folder[40]; /* /proc/12/shared */
    unsigned uses;
    int others; /* that haven't finished */
    Queue main_waits; /* until there are none */
    atomic_bool ended_lately;
    struct {
        bool used;
        void (*destructor)(void *);
    } keys[KEYS];
} threads;

/* Something that a real library would have to survive, or that is wrong here. */
static NOINLINE _Noreturn void give_up(void)
{
    LOG("posix-threads: the library can't go on");
    program_exit(98);
}

/* ---- Which slot am I ---- */

#ifdef __riscv
/* The kernel keeps this register for each thread. */
static inline void set_own_slot(Slot *slot)
{
    __asm__ volatile("mv tp, %0" : : "r"(slot));
}

static inline Slot *own_slot(void)
{
    Slot *slot;

    __asm__ volatile("mv %0, tp" : "=r"(slot));
    return slot;
}
#else
/* On the PC it is Linux's, so it is found by the stack: the one that begins closest above this function. */
static inline void set_own_slot(Slot *slot)
{
    (void)slot;
}

static NOINLINE Slot *own_slot(void)
{
    uintptr_t here = (uintptr_t)__builtin_frame_address(0), best = UINTPTR_MAX;
    Slot *own = NULL;

    for (Slot *s = threads.slots; s < threads.slots + SLOTS; s++) {
        uintptr_t top = atomic_load_explicit(&s->top, memory_order_relaxed);

        if (top >= here && top < best) {
            best = top;
            own = s;
        }
    }
    if (!own)
        give_up();
    return own;
}
#endif

static inline int *errno_place(void)
{
    return &own_slot()->error;
}
#define errno (*errno_place())

static inline int fail(int error)
{
    errno = error;
    return -1;
}

/* ---- Time ---- */

/* Microseconds since the start of the computer. */
static inline int64_t clock_now(void)
{
    int64_t now;

    if (db_get_int(threads.clock, "uptime", &now) != OK)
        give_up();
    return now;
}

/* In milliseconds, and half an hour at most: programs can't divide 64 bits on the Nano, without a C library. So who
 * waits asks again after a limit. */
static inline uint32_t limit_of(int64_t until)
{
    if (until == NO_LIMIT)
        return FOREVER;
    int64_t left = until - clock_now();
    return left <= 0 ? 0 : left > INT32_MAX ? INT32_MAX / 1000 : ((uint32_t)left + 999) / 1000;
}

/* ---- Things without a name ---- */

static inline void remove_name(const char *folder, const char *name)
{
    Database *db;

    if (db_open(folder, OPEN_WRITE, &db, NULL, FOREVER) != OK || db_remove(db, name) != OK || db_close(db) != OK)
        give_up();
}

static inline const char *path_in(char path[80], const char *folder, const char *name)
{
    size_t size = 0;

    while (*folder)
        path[size++] = *folder++;
    path[size++] = '/';
    while (*name && size < 79)
        path[size++] = *name++;
    path[size] = '\0';
    return path;
}

/* A stream of bytes that only this program has. No two at once with the same letter and number. */
static NOINLINE Error new_stream(char letter, int number, Stream **stream)
{
    char name[] = { letter, (char)('0' + number / 10), (char)('0' + number % 10), '\0' }, path[80];
    Error e = create_stream(threads.folder, name, false, 0);

    if (e != OK)
        return e;
    e = stream_open(path_in(path, threads.folder, name), OPEN_READ | OPEN_WRITE, stream, FOREVER);
    remove_name(threads.folder, name);
    return e;
}

/* ---- The guard, and waiting ---- */

static inline void guard(void)
{
    Error e;

    while ((e = res_lock(HANDLE(threads.guard), FOREVER, NULL)) == ERROR_INTERRUPTED)
        ;
    if (e != OK)
        give_up();
}

static inline void unguard(void)
{
    if (res_unlock(HANDLE(threads.guard)) != OK)
        give_up();
}

/* Before the guard, for who may have to wait. */
static inline void ready_to_wait(Slot *me)
{
    if (!me->wake && new_stream('w', (int)(me - threads.slots), &me->wake) != OK)
        give_up();
}

/* With the guard. */
static inline void enter_queue(Slot *me, Queue *queue, bool can_cancel)
{
    me->queue = queue;
    me->can_cancel = can_cancel;
    me->next = NULL;
    if (queue->last)
        queue->last->next = me;
    else
        queue->first = me;
    queue->last = me;
}

/* With the guard. */
static inline void leave_queue(Slot *slot)
{
    Queue *queue = slot->queue;
    Slot *before = NULL;

    for (Slot *s = queue->first; s != slot; s = s->next)
        before = s;
    if (before)
        before->next = slot->next;
    else
        queue->first = slot->next;
    if (queue->last == slot)
        queue->last = before;
    slot->queue = NULL;
}

/* With the guard. Who gets a slot must wake it. */
static inline Slot *take_first(Queue *queue)
{
    Slot *slot = queue->first;

    if (slot)
        leave_queue(slot);
    return slot;
}

/* The bytes of a thread's stream. */
#define GO_ON 'g'
#define CANCEL 'c'

static inline void write_byte(Stream *stream, char byte)
{
    Error e;

    while ((e = stream_write(stream, &byte, 1, NULL, FOREVER)) == ERROR_INTERRUPTED)
        ;
    if (e != OK)
        give_up();
}

/* Without the guard. The slot can't end or wait again before it has this byte. */
static inline void wake(Slot *slot)
{
    if (slot)
        write_byte(slot->wake, GO_ON);
}

static inline void wake_all(Queue *queue)
{
    Queue woken;

    guard();
    woken = *queue;
    *queue = (Queue){ 0 };
    for (Slot *s = woken.first; s; s = s->next)
        s->queue = NULL;
    unguard();
    for (Slot *s = woken.first, *next; s; s = next) {
        next = s->next; /* once woken, it may wait elsewhere */
        wake(s);
    }
}

/* After enter_queue, without the guard. 0, ETIMEDOUT or ECANCELED. */
static NOINLINE int wait_in_queue(Slot *me, int64_t until)
{
    for (;;) {
        char byte;
        Error e = stream_read(me->wake, &byte, 1, NULL, limit_of(until));

        if (e == OK)
            return byte == CANCEL ? ECANCELED : 0;
        if (e == ERROR_INTERRUPTED)
            continue;
        if (e != ERROR_TIME_LIMIT)
            give_up();
        if (limit_of(until) > 0)
            continue;
        guard();
        bool still = me->queue != NULL;
        if (still)
            leave_queue(me);
        unguard();
        if (still)
            return ETIMEDOUT;
        until = NO_LIMIT; /* somebody has just taken it out, so its byte comes */
    }
}

/* Until the stream may have something, or for no reason. 0, ETIMEDOUT, EINTR or ECANCELED. */
static NOINLINE int wait_for_stream(Slot *me, Stream *stream, int64_t until)
{
    ready_to_wait(me);
    guard();
    bool cancelled = atomic_load(&me->cancelled) && !me->leaving;
    me->in_stream = !cancelled;
    unguard();
    if (cancelled)
        return ECANCELED;
    Wait waits[] = { { HANDLE(stream), WAIT_READ, false }, { HANDLE(me->wake), WAIT_READ, false } };
    Error e = res_wait(waits, 2, limit_of(until));
    guard();
    cancelled = !me->in_stream; /* pthread_cancel has written a byte */
    me->in_stream = false;
    unguard();
    if (cancelled) {
        char byte;

        if (stream_read(me->wake, &byte, 1, NULL, 0) != OK || byte != CANCEL)
            give_up();
        return ECANCELED;
    }
    if (e == ERROR_TIME_LIMIT && limit_of(until) > 0)
        return 0;
    return e == OK ? 0 : e == ERROR_TIME_LIMIT ? ETIMEDOUT : e == ERROR_INTERRUPTED ? EINTR : EIO;
}

/* ---- The end of a thread ---- */

static inline void run_cleanups(Slot *me)
{
    while (me->cleanups) {
        Cleanup *c = me->cleanups;

        me->cleanups = c->next;
        c->run(c->data);
    }
}

/* A destructor may set other values, so again, 4 times at most, as POSIX allows. */
static inline void destroy_values(Slot *me)
{
    bool again = true;

    for (int i = 0; i < 4 && again; i++) {
        again = false;
        for (int k = 0; k < KEYS; k++) {
            void *value = me->values[k];

            me->values[k] = NULL;
            if (value && threads.keys[k].used && threads.keys[k].destructor) {
                threads.keys[k].destructor(value);
                again = true;
            }
        }
    }
}

/* With the guard. Its stream stays. */
static inline void free_slot(Slot *slot)
{
    *slot = (Slot){ .wake = slot->wake };
}

/* The last thing that a thread does with its slot. */
static void finish(Slot *me)
{
    destroy_values(me);
    guard();
    bool is_main = me == threads.slots;
    if (!is_main) {
        threads.others--;
        atomic_store(&me->top, 0);
    }
    me->finished = true;
    Slot *joining = take_first(&me->joining);
    Slot *waiting = threads.others == 0 ? take_first(&threads.main_waits) : NULL;
    if (me->detached)
        free_slot(me);
    atomic_store(&threads.ended_lately, true);
    unguard();
    wake(joining);
    wake(waiting);
}

static NOINLINE _Noreturn void pthread_exit(void *result)
{
    Slot *me = own_slot();

    me->leaving = true;
    me->result = result;
    run_cleanups(me);
    if (me != threads.slots)
        __builtin_longjmp(me->way_out, 1);

    /* The program goes on without its main thread, and ends with the last of the others. */
    ready_to_wait(me);
    finish(me);
    guard();
    bool others = threads.others > 0;
    if (others)
        enter_queue(me, &threads.main_waits, false);
    unguard();
    if (others)
        wait_in_queue(me, NO_LIMIT);
    program_exit(0);
}

/* The function of every thread. */
static NOINLINE void thread_main(void *data)
{
    Slot *me = data;

    atomic_store(&me->top, (uintptr_t)__builtin_frame_address(0));
    set_own_slot(me);
    if (__builtin_setjmp(me->way_out) == 0) {
        me->result = me->run(me->data);
        me->leaving = true;
    }
    finish(own_slot());
}

/* ---- Threads ---- */

/* First of all in main. */
static NOINLINE void threads_init(void)
{
    char digits[12], path[80];
    size_t size = sizeof "/proc/" - 1, count = 0;

    threads.slots[0].number = SLOTS;
    atomic_store(&threads.slots[0].top, (uintptr_t)__builtin_frame_address(0) + 256); /* main's own variables */
    set_own_slot(&threads.slots[0]);
    for (int rest = process_own()->number; rest; rest /= 10)
        digits[count++] = (char)('0' + rest % 10);
    __builtin_memcpy(threads.folder, "/proc/", size);
    while (count)
        threads.folder[size++] = digits[--count];
    __builtin_memcpy(threads.folder + size, "/shared", sizeof "/shared");
    if (create_block(threads.folder, "guard", 0) != OK ||
        block_open(path_in(path, threads.folder, "guard"), OPEN_READ, &threads.guard) != OK ||
        db_open("/dev/clock", OPEN_READ, &threads.clock, NULL, 0) != OK)
        give_up();
    remove_name(threads.folder, "guard");
}

typedef struct {
    size_t stack; /* 0: the kernel's usual one */
    bool detached;
} pthread_attr_t;

/* With the guard. NULL: no such thread now. */
static inline Slot *find_slot(pthread_t thread)
{
    Slot *slot = &threads.slots[thread % SLOTS];

    return thread && slot->number == thread ? slot : NULL;
}

static inline int pthread_create(pthread_t *thread, const pthread_attr_t *attributes, void *(*run)(void *), void *data)
{
    Slot *slot = threads.slots + 1;

    guard();
    while (slot < threads.slots + SLOTS && slot->number)
        slot++;
    if (slot == threads.slots + SLOTS) {
        unguard();
        return EAGAIN;
    }
    slot->number = ++threads.uses * SLOTS + SLOTS + (unsigned)(slot - threads.slots);
    slot->run = run;
    slot->data = data;
    slot->detached = attributes && attributes->detached;
    threads.others++;
    unguard();
    *thread = slot->number;

    size_t stack = attributes ? attributes->stack : 0;
    Error e = thread_start("posix", thread_main, slot, stack, NULL);
    /* One that has finished, and was even joined, may still have its stack for a moment. */
    for (int ms = 0; e == ERROR_NO_MEMORY && atomic_load(&threads.ended_lately) && ms < LEAVING_MS; ms++) {
        sleep_ms(1);
        e = thread_start("posix", thread_main, slot, stack, NULL);
    }
    if (e == OK)
        return 0;
    guard();
    atomic_store(&threads.ended_lately, false);
    threads.others--;
    free_slot(slot);
    unguard();
    return e == ERROR_NO_MEMORY ? EAGAIN : EINVAL;
}

static inline pthread_t pthread_self(void)
{
    return own_slot()->number;
}

#define PTHREAD_CANCELED ((void *)-1)

static inline void pthread_testcancel(void)
{
    Slot *me = own_slot();

    if (atomic_load(&me->cancelled) && !me->leaving)
        pthread_exit(PTHREAD_CANCELED);
}

static inline int pthread_cancel(pthread_t thread)
{
    guard();
    Slot *slot = find_slot(thread);
    bool write = false;
    if (slot && !slot->finished && !slot->leaving) {
        atomic_store(&slot->cancelled, true);
        write = slot->in_stream || (slot->queue && slot->can_cancel);
        if (slot->in_stream)
            slot->in_stream = false;
        else if (write)
            leave_queue(slot);
    }
    Stream *stream = write ? slot->wake : NULL;
    if (stream) /* with the guard: wait_for_stream reads it as soon as it has it */
        write_byte(stream, CANCEL);
    unguard();
    return slot ? 0 : ESRCH;
}

static inline int pthread_join(pthread_t thread, void **result)
{
    Slot *me = own_slot();
    int e = 0;

    if (thread == me->number)
        return EDEADLK;
    pthread_testcancel();
    ready_to_wait(me);
    guard();
    Slot *slot = find_slot(thread);
    if (!slot || slot->detached || slot->joining.first) {
        unguard();
        return slot ? EINVAL : ESRCH;
    }
    if (!slot->finished) {
        bool cancelled = atomic_load(&me->cancelled) && !me->leaving;

        if (!cancelled)
            enter_queue(me, &slot->joining, !me->leaving);
        unguard();
        e = cancelled ? ECANCELED : wait_in_queue(me, NO_LIMIT);
        if (e == ECANCELED)
            pthread_exit(PTHREAD_CANCELED);
        guard();
    }
    if (result)
        *result = slot->result;
    free_slot(slot);
    unguard();
    return 0;
}

static inline int pthread_detach(pthread_t thread)
{
    guard();
    Slot *slot = find_slot(thread);
    int e = !slot ? ESRCH : slot->detached || slot->joining.first ? EINVAL : 0;
    if (e == 0 && slot->finished)
        free_slot(slot);
    else if (e == 0)
        slot->detached = true;
    unguard();
    return e;
}

/* In pairs, in one block, as in POSIX. */
#define pthread_cleanup_push(function, argument)                                          \
    {                                                                                     \
        Cleanup cleanup_here = { (function), (argument), own_slot()->cleanups };          \
        own_slot()->cleanups = &cleanup_here;
#define pthread_cleanup_pop(run_it)                                                       \
        own_slot()->cleanups = cleanup_here.next;                                         \
        if (run_it)                                                                       \
            cleanup_here.run(cleanup_here.data);                                          \
    }

/* ---- Values of each thread ---- */

typedef int pthread_key_t;

static inline int pthread_key_create(pthread_key_t *key, void (*destructor)(void *))
{
    int k = 0;

    guard();
    while (k < KEYS && threads.keys[k].used)
        k++;
    if (k < KEYS) {
        threads.keys[k].used = true;
        threads.keys[k].destructor = destructor;
        for (int i = 0; i < SLOTS; i++)
            threads.slots[i].values[k] = NULL;
    }
    unguard();
    *key = k;
    return k < KEYS ? 0 : EAGAIN;
}

static inline int pthread_key_delete(pthread_key_t key)
{
    guard();
    threads.keys[key].used = false;
    unguard();
    return 0;
}

static inline void *pthread_getspecific(pthread_key_t key)
{
    return own_slot()->values[key];
}

static inline int pthread_setspecific(pthread_key_t key, const void *value)
{
    own_slot()->values[key] = (void *)value;
    return 0;
}

/* ---- Mutexes ---- */

enum { FREE, TAKEN, TAKEN_AND_WAITED_FOR }; /* the last one: the queue may have somebody */
enum { PTHREAD_MUTEX_NORMAL, PTHREAD_MUTEX_RECURSIVE, PTHREAD_MUTEX_ERRORCHECK };

typedef struct {
    atomic_int state; /* TAKEN_AND_WAITED_FOR changes only with the guard */
    int kind;
    atomic_uint owner; /* of the two kinds that ask; 0: nobody */
    int depth;
    Queue queue;
} pthread_mutex_t;

#define PTHREAD_MUTEX_INITIALIZER { 0 }

/* kind: in place of POSIX's attributes. */
static inline int pthread_mutex_init(pthread_mutex_t *mutex, int kind)
{
    *mutex = (pthread_mutex_t){ .kind = kind };
    return 0;
}

static inline bool change_state(pthread_mutex_t *mutex, int from, int to)
{
    return atomic_compare_exchange_strong(&mutex->state, &from, to);
}

/* Who gives the mutex back hands it to the first in the queue: its state never says free in between. */
static NOINLINE int wait_for_mutex(pthread_mutex_t *mutex, int64_t until)
{
    Slot *me = own_slot();

    ready_to_wait(me);
    guard();
    while (atomic_load(&mutex->state) != TAKEN_AND_WAITED_FOR && !change_state(mutex, TAKEN, TAKEN_AND_WAITED_FOR))
        if (change_state(mutex, FREE, TAKEN)) {
            unguard();
            return 0;
        }
    enter_queue(me, &mutex->queue, false);
    unguard();
    return wait_in_queue(me, until);
}

static inline int lock_until(pthread_mutex_t *mutex, bool wait, int64_t until)
{
    if (mutex->kind != PTHREAD_MUTEX_NORMAL && atomic_load(&mutex->owner) == pthread_self()) {
        if (mutex->kind == PTHREAD_MUTEX_ERRORCHECK)
            return wait ? EDEADLK : EBUSY;
        mutex->depth++;
        return 0;
    }
    if (!change_state(mutex, FREE, TAKEN)) {
        int e = wait ? wait_for_mutex(mutex, until) : EBUSY;

        if (e != 0)
            return e;
    }
    if (mutex->kind != PTHREAD_MUTEX_NORMAL) {
        atomic_store(&mutex->owner, pthread_self());
        mutex->depth = 1;
    }
    return 0;
}

static inline int pthread_mutex_lock(pthread_mutex_t *mutex)
{
    return lock_until(mutex, true, NO_LIMIT);
}

static inline int pthread_mutex_trylock(pthread_mutex_t *mutex)
{
    return lock_until(mutex, false, 0);
}

static inline int pthread_mutex_timedlock(pthread_mutex_t *mutex, int64_t until)
{
    return lock_until(mutex, true, until);
}

static NOINLINE void hand_over(pthread_mutex_t *mutex)
{
    guard();
    Slot *next = take_first(&mutex->queue);
    if (!next)
        atomic_store(&mutex->state, FREE); /* the last one gave up at its limit */
    else if (!mutex->queue.first)
        atomic_store(&mutex->state, TAKEN);
    unguard();
    wake(next);
}

static inline int pthread_mutex_unlock(pthread_mutex_t *mutex)
{
    if (mutex->kind != PTHREAD_MUTEX_NORMAL) {
        if (atomic_load(&mutex->owner) != pthread_self())
            return EPERM;
        if (--mutex->depth > 0)
            return 0;
        atomic_store(&mutex->owner, 0);
    }
    if (!change_state(mutex, TAKEN, FREE))
        hand_over(mutex);
    return 0;
}

/* ---- Conditions ---- */

typedef struct {
    Queue queue;
} pthread_cond_t;

#define PTHREAD_COND_INITIALIZER { { 0 } }

/* A recursive mutex must be taken only once. */
static NOINLINE int pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex, int64_t until)
{
    Slot *me = own_slot();

    pthread_testcancel();
    if (mutex->kind != PTHREAD_MUTEX_NORMAL && atomic_load(&mutex->owner) != me->number)
        return EPERM;
    ready_to_wait(me);
    guard();
    bool cancelled = atomic_load(&me->cancelled) && !me->leaving;
    if (!cancelled)
        enter_queue(me, &cond->queue, !me->leaving);
    unguard();
    if (cancelled)
        pthread_exit(PTHREAD_CANCELED);
    pthread_mutex_unlock(mutex);
    int e = wait_in_queue(me, until);
    pthread_mutex_lock(mutex);
    if (e == ECANCELED)
        pthread_exit(PTHREAD_CANCELED);
    return e;
}

static inline int pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex)
{
    return pthread_cond_timedwait(cond, mutex, NO_LIMIT);
}

/* Whether somebody was waiting. */
static inline bool wake_one(pthread_cond_t *cond)
{
    guard();
    Slot *slot = take_first(&cond->queue);
    unguard();
    wake(slot);
    return slot != NULL;
}

static inline int pthread_cond_signal(pthread_cond_t *cond)
{
    wake_one(cond);
    return 0;
}

static inline int pthread_cond_broadcast(pthread_cond_t *cond)
{
    wake_all(&cond->queue);
    return 0;
}

/* ---- Once ---- */

typedef struct {
    atomic_int state; /* 0: not yet; 1: it runs; 2: done */
    Queue queue;
} pthread_once_t;

#define PTHREAD_ONCE_INIT { 0 }

static inline int pthread_once(pthread_once_t *once, void (*run)(void))
{
    Slot *me = own_slot();

    if (atomic_load(&once->state) == 2)
        return 0;
    ready_to_wait(me);
    guard();
    int state = atomic_load(&once->state);
    if (state == 0)
        atomic_store(&once->state, 1);
    else if (state == 1)
        enter_queue(me, &once->queue, false);
    unguard();
    if (state == 1)
        return wait_in_queue(me, NO_LIMIT);
    if (state == 0) {
        run();
        guard();
        atomic_store(&once->state, 2);
        unguard();
        wake_all(&once->queue);
    }
    return 0;
}

/* ---- Reading ---- */

/* As read in POSIX, which can be cancelled while it waits. How many bytes, or -1. */
static inline int read_or_cancel(Stream *stream, void *to, size_t size)
{
    for (;;) {
        size_t got;

        pthread_testcancel();
        Error e = stream_read(stream, to, size, &got, 0);
        if (e == OK)
            return (int)got;
        if (e != ERROR_TIME_LIMIT)
            return e == ERROR_STREAM_END ? 0 : fail(EIO);
        int error = wait_for_stream(own_slot(), stream, NO_LIMIT);
        if (error != 0 && error != ECANCELED)
            return fail(error);
    }
}

/* ---- Semaphores ---- */

/* Of one program: the count, below 0 for each one that waits; the stream has a byte for each of those that may go on.
 * Between programs: only the stream, where each byte is 1. */
typedef struct {
    atomic_int count;
    bool between_programs;
    Stream *stream; /* NULL: free, in the table of named ones */
} sem_t;

static inline int sem_init(sem_t *sem, int shared, unsigned value)
{
    static atomic_int made;

    if (shared)
        return fail(EINVAL);
    *sem = (sem_t){ .count = (int)value };
    return new_stream('s', atomic_fetch_add(&made, 1) % 100, &sem->stream) == OK ? 0 : fail(ENOMEM);
}

static inline int sem_destroy(sem_t *sem)
{
    stream_close(sem->stream);
    return 0;
}

/* Also in the function of process_on_signal: it takes no lock. */
static inline int sem_post(sem_t *sem)
{
    static const char one = 1;

    if (sem->between_programs)
        return stream_write(sem->stream, &one, 1, NULL, 0) == OK ? 0 : fail(EOVERFLOW);
    if (atomic_fetch_add(&sem->count, 1) < 0)
        write_byte(sem->stream, one);
    return 0;
}

static inline int sem_trywait(sem_t *sem)
{
    char byte;

    if (sem->between_programs)
        return stream_read(sem->stream, &byte, 1, NULL, 0) == OK ? 0 : fail(EAGAIN);
    int count = atomic_load(&sem->count);
    while (count > 0)
        if (atomic_compare_exchange_weak(&sem->count, &count, count - 1))
            return 0;
    return fail(EAGAIN);
}

/* False: somebody has already added 1 for it, so its byte comes. */
static inline bool stop_waiting(sem_t *sem)
{
    int count = atomic_load(&sem->count);

    while (count < 0)
        if (atomic_compare_exchange_weak(&sem->count, &count, count + 1))
            return true;
    return false;
}

static NOINLINE int sem_timedwait(sem_t *sem, int64_t until)
{
    char byte;
    int e = 0;

    pthread_testcancel();
    if (!sem->between_programs && atomic_fetch_sub(&sem->count, 1) > 0)
        return 0;
    while (e == 0) {
        /* Another one may have taken the byte that ended the wait. */
        if (stream_read(sem->stream, &byte, 1, NULL, 0) == OK)
            return 0;
        e = wait_for_stream(own_slot(), sem->stream, until);
    }
    if (!sem->between_programs && !stop_waiting(sem)) {
        Error read;

        while ((read = stream_read(sem->stream, &byte, 1, NULL, FOREVER)) == ERROR_INTERRUPTED)
            ;
        if (read != OK)
            give_up();
        return 0; /* if it was cancelled, that is for its next wait */
    }
    if (e == ECANCELED)
        pthread_exit(PTHREAD_CANCELED);
    return fail(e);
}

static inline int sem_wait(sem_t *sem)
{
    return sem_timedwait(sem, NO_LIMIT);
}

enum { O_CREAT = 1, O_EXCL = 2 };

/* name: "/" and at most 60 bytes. NULL after an error, where POSIX has SEM_FAILED. */
static inline sem_t *sem_open(const char *name, int how, unsigned value)
{
    static sem_t table[NAMED_SEMAPHORES];
    sem_t *sem = table;
    char path[80];
    bool created = false;

    if (how & O_CREAT) {
        Error e = create_stream("/shared", name + 1, false, 0);

        created = e == OK;
        if (!created && (e != ERROR_FILE_EXISTS || (how & O_EXCL))) {
            errno = e == ERROR_FILE_EXISTS ? EEXIST : ENOMEM;
            return NULL;
        }
    }
    guard();
    while (sem < table + NAMED_SEMAPHORES && sem->stream)
        sem++;
    Error e = sem == table + NAMED_SEMAPHORES
                  ? ERROR_TOO_MANY_OPEN
                  : stream_open(path_in(path, "/shared", name + 1), OPEN_READ | OPEN_WRITE, &sem->stream, 0);
    unguard();
    if (e != OK) {
        errno = e == ERROR_FILE_NOT_FOUND ? ENOENT : ENOMEM;
        return NULL;
    }
    sem->between_programs = true;
    for (unsigned i = 0; created && i < value; i++)
        sem_post(sem);
    return sem;
}

static inline int sem_close(sem_t *sem)
{
    guard();
    stream_close(sem->stream);
    sem->stream = NULL;
    unguard();
    return 0;
}

static inline int sem_unlink(const char *name)
{
    Database *db;

    if (db_open("/shared", OPEN_WRITE, &db, NULL, FOREVER) != OK)
        return fail(EIO);
    Error e = db_remove(db, name + 1);
    if (e == OK)
        e = res_flush(HANDLE(db), NULL);
    if (e != OK)
        db_undo(db);
    db_close(db);
    return e == OK ? 0 : fail(ENOENT);
}

#endif
