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

/* The threads of Linux's libraries, such as those that draw the window, go on. */
static void on_freeze(int number)
{
    (void)number;
    while (self)
        pause();
}

void threads_freeze(void)
{
    static _Alignas(struct dirent64) char entries[32768]; /* not on the stack: it may be what ran out */
    /* ONSTACK: a program may have used all of its stack. */
    struct sigaction action = { .sa_handler = on_freeze, .sa_flags = SA_RESTART | SA_ONSTACK };
    pid_t process = getpid(), this_thread = gettid();
    long size;

    if (atomic_exchange(&frozen, true))
        return;
    sigaddset(&action.sa_mask, STOP_SIGNAL); /* it would take the thread out of on_freeze */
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
        on_freeze(0);
    fault_stack_set(self->fault_stack);
    pthread_setname_np(pthread_self(), self->name);
    self->run(self->arg);
    fault_stack_set(NULL);
    thread_free(self);
    return NULL;
}

Thread *thread_create(const char *name, void (*run)(void *), void *arg,
                      size_t stack, int priority)
{
    (void)priority; /* Linux shares the processor by itself */
    check_no_irq_lock("thread_create");

    Thread *t = calloc(1, sizeof *t);
    if (!t)
        return NULL;
    if (!memory_reserve(stack)) {
        free(t);
        return NULL;
    }
    t->stack = stack;
    t->run = run;
    t->arg = arg;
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
    int error = pthread_attr_setstacksize(&attr, stack > MIN_STACK ? stack : MIN_STACK);
    if (!error)
        error = pthread_create(&id, &attr, start, t);
    pthread_attr_destroy(&attr);

    if (error) {
        thread_free(t);
        return NULL;
    }
    return t;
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
