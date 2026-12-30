#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include "kernel.h"
#include "pc.h"
#include "platform.h"

/* Linux's C library needs far more stack than the Nano's. */
#define MIN_STACK (256 * 1024)

static _Thread_local Thread *self;

/* ---- After a kernel crash ---- */

#define FREEZE_SIGNAL SIGUSR2

static atomic_bool frozen;

bool threads_frozen(void)
{
    return atomic_load(&frozen);
}

/* The threads of Linux's libraries, such as those that draw the window, go on. */
static void freeze_self(void)
{
    while (self)
        pause();
}

static void on_freeze(int number, siginfo_t *info, void *context)
{
    (void)number;
    (void)info;
    if (self && atomic_load(&self->program.in_program) && !atomic_load(&self->program.paused)) {
        code_note_place(&self->program, context);
        atomic_store(&self->program.paused, true);
    }
    freeze_self();
}

void threads_freeze(void)
{
    static _Alignas(struct dirent64) char entries[32768]; /* not on the stack: it may be what ran out */
    /* ONSTACK: a program may have used all of its stack. */
    struct sigaction action = { .sa_sigaction = on_freeze,
                                .sa_flags = SA_SIGINFO | SA_RESTART | SA_ONSTACK };
    pid_t process = getpid(), this_thread = gettid();
    long size;

    if (atomic_exchange(&frozen, true))
        return;
    /* They would take the thread out of on_freeze. */
    sigaddset(&action.sa_mask, STOP_SIGNAL);
    sigaddset(&action.sa_mask, INTERRUPT_SIGNAL);
    sigaction(FREEZE_SIGNAL, &action, NULL);
    /* Not opendir: it allocates memory. */
    int fd = open("/proc/self/task", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    while (fd >= 0 && (size = syscall(SYS_getdents64, fd, entries, sizeof entries)) > 0)
        for (long i = 0; i < size;) {
            const struct dirent64 *entry = (const struct dirent64 *)&entries[i];
            pid_t thread = atoi(entry->d_name); /* 0 for "." and ".." */

            if (thread != 0 && thread != this_thread)
                tgkill(process, thread, FREEZE_SIGNAL);
            i += entry->d_reclen;
        }
    close(fd);
}

/* ---- The list of threads ---- */

/* A crash may stop a thread in the middle of a change, so each one is a single store, and the
 * list is always whole. */
static _Atomic(Thread *) threads;
static pthread_mutex_t threads_mutex = PTHREAD_MUTEX_INITIALIZER;

static void list_add(Thread *t)
{
    pthread_mutex_lock(&threads_mutex);
    atomic_store(&t->next, atomic_load(&threads));
    atomic_store(&threads, t);
    pthread_mutex_unlock(&threads_mutex);
}

static void list_remove(Thread *t)
{
    _Atomic(Thread *) *link = &threads;

    pthread_mutex_lock(&threads_mutex);
    while (atomic_load(link) != t)
        link = &atomic_load(link)->next;
    atomic_store(link, atomic_load(&t->next));
    pthread_mutex_unlock(&threads_mutex);
}

/* What a stack has where nothing was ever written, as in FreeRTOS. */
#define UNUSED UINT64_C(0xa5a5a5a5a5a5a5a5)
/* Below the frame of the function that fills: what it may still use itself. */
#define FILL_MARGIN 1024

/* Not seen by ThreadSanitizer, here and in the next one: the stack is in use meanwhile. */
__attribute__((noinline, no_sanitize("thread")))
static void fill_stack(uintptr_t start)
{
    uintptr_t end = (uintptr_t)__builtin_frame_address(0) - FILL_MARGIN;

    for (volatile uint64_t *p = (uint64_t *)start; (uintptr_t)(p + 1) <= end; p++)
        *p = UNUSED;
}

__attribute__((noinline, no_sanitize("thread")))
static size_t stack_used(uintptr_t start, uintptr_t end)
{
    const volatile uint64_t *p = (const uint64_t *)start;

    while ((uintptr_t)p < end && *p == UNUSED)
        p++;
    return end - (uintptr_t)p;
}

/* The C library reuses the stacks of threads that have ended, so they aren't empty. */
static void prepare_stack(Thread *t)
{
    pthread_attr_t attributes;
    void *start;
    size_t size;

    if (pthread_getattr_np(pthread_self(), &attributes) != 0)
        return; /* the size stays unknown */
    pthread_attr_getstack(&attributes, &start, &size);
    pthread_attr_destroy(&attributes);
    fill_stack((uintptr_t)start);
    t->stack_start = (uintptr_t)start;
    t->stack_end = (uintptr_t)start + size;
}

static uint64_t cpu_time_us(const Thread *t)
{
    clockid_t clock;
    struct timespec time;

    if (pthread_getcpuclockid(t->id, &clock) != 0 || clock_gettime(clock, &time) != 0)
        return CPU_TIME_UNKNOWN;
    return (uint64_t)time.tv_sec * 1000000 + (uint64_t)time.tv_nsec / 1000;
}

static void describe(const Thread *t, ThreadInfo *info)
{
    *info = (ThreadInfo){ .thread = t, .priority = atomic_load(&t->priority) };
    memcpy(info->name, t->name, sizeof info->name);
    if (!atomic_load(&t->started))
        return;
    info->cpu_us = cpu_time_us(t);
    info->stack = t->stack_end - t->stack_start;
    info->stack_used = stack_used(t->stack_start, t->stack_end);
}

size_t threads_list(ThreadInfo *list, size_t size)
{
    bool locked = !threads_frozen();
    size_t count = 0;

    /* While it is locked no thread in the list can end. */
    if (locked)
        pthread_mutex_lock(&threads_mutex);
    for (const Thread *t = atomic_load(&threads); t; t = atomic_load(&t->next)) {
        if (count < size)
            describe(t, &list[count]);
        count++;
    }
    if (locked)
        pthread_mutex_unlock(&threads_mutex);
    return count;
}

bool thread_info(const Thread *wanted, ThreadInfo *info)
{
    bool locked = !threads_frozen();

    if (locked)
        pthread_mutex_lock(&threads_mutex);
    const Thread *t = atomic_load(&threads);
    while (t && t != wanted)
        t = atomic_load(&t->next);
    if (t)
        describe(t, info);
    if (locked)
        pthread_mutex_unlock(&threads_mutex);
    return t;
}

/* ---- The calls ---- */

static void thread_free(Thread *t)
{
    pthread_cond_destroy(&t->wake);
    pthread_mutex_destroy(&t->mutex);
    memory_release(t->stack);
    free(t);
}

static void *start(void *arg)
{
    self = arg;
    self->id = pthread_self();
    if (atomic_load(&frozen)) /* the signal may have come before self was known */
        freeze_self();
    fault_stack_set(self->fault_stack, sizeof self->fault_stack);
    pthread_setname_np(pthread_self(), self->name);
    prepare_stack(self);
    atomic_store(&self->started, true);
    self->run(self->arg);
    list_remove(self);
    fault_stack_set(NULL, 0);
    thread_free(self);
    return NULL;
}

/* Only to show it: Linux shares the processor by itself. */
void thread_set_priority(Thread *t, int priority)
{
    atomic_store(&t->priority, priority);
}

Thread *thread_create_for(Code *code, const char *name, void (*run)(void *), void *arg, size_t stack,
                          int priority)
{
    check_no_irq_lock("thread_create");

    Thread *t = calloc(1, sizeof *t);
    if (!t)
        return NULL;
    if (!memory_reserve(stack)) {
        free(t);
        return NULL;
    }
    t->stack = stack;
    thread_set_priority(t, priority);
    t->run = run;
    t->arg = arg;
    t->further_of = code;
    strncpy(t->name, name, sizeof t->name - 1);
    pthread_mutex_init(&t->mutex, NULL);

    /* The monotonic clock, so that changing the PC's time doesn't disturb sleeps. */
    pthread_condattr_t clock;
    pthread_condattr_init(&clock);
    pthread_condattr_setclock(&clock, CLOCK_MONOTONIC);
    pthread_cond_init(&t->wake, &clock);
    pthread_condattr_destroy(&clock);

    pthread_attr_t attr;
    pthread_t id;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    list_add(t); /* first, since it may end before pthread_create returns */
    size_t size = (stack > MIN_STACK ? stack : MIN_STACK) + (code ? PROGRAM_STACK_GAP : 0);
    int error = pthread_attr_setstacksize(&attr, size);
    if (!error)
        error = pthread_create(&id, &attr, start, t);
    pthread_attr_destroy(&attr);

    if (error) {
        list_remove(t);
        thread_free(t);
        return NULL;
    }
    return t;
}

Thread *thread_create(const char *name, void (*run)(void *), void *arg,
                      size_t stack, int priority)
{
    return thread_create_for(NULL, name, run, arg, stack, priority);
}

const char *thread_own_name(void)
{
    static _Thread_local char name[16]; /* Linux's limit */

    if (self)
        return self->name;
    return pthread_getname_np(pthread_self(), name, sizeof name) == 0 && name[0] ? name : "?";
}

Thread *thread_self(void)
{
    return self;
}

static struct timespec time_after(uint32_t ms)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    t.tv_sec += ms / 1000;
    t.tv_nsec += (ms % 1000) * 1000000L;
    if (t.tv_nsec >= 1000000000L) {
        t.tv_sec++;
        t.tv_nsec -= 1000000000L;
    }
    return t;
}

bool thread_sleep(uint32_t ms)
{
    check_no_irq_lock("thread_sleep");
    if (!self)
        kernel_crash("thread_sleep called outside the kernel's threads");

    struct timespec end = time_after(ms == FOREVER ? 0 : ms);

    pthread_mutex_lock(&self->mutex);
    /* In a loop: condition variables can also wake by themselves. */
    while (!self->woken) {
        if (ms == FOREVER)
            pthread_cond_wait(&self->wake, &self->mutex);
        else if (pthread_cond_timedwait(&self->wake, &self->mutex, &end) == ETIMEDOUT)
            break;
    }
    bool woken = self->woken;
    self->woken = false;
    pthread_mutex_unlock(&self->mutex);
    return woken;
}

void thread_wake(Thread *t)
{
    check_no_irq_lock("thread_wake");
    /* Signals with the mutex held, so that t can't end and free itself in between. */
    pthread_mutex_lock(&t->mutex);
    t->woken = true;
    pthread_cond_signal(&t->wake);
    pthread_mutex_unlock(&t->mutex);
}
