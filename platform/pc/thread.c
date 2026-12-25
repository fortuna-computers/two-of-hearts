#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "kernel.h"
#include "pc.h"
#include "platform.h"

/* Linux's C library needs far more stack than the Nano's. */
#define MIN_STACK (256 * 1024)

struct Thread {
    void (*run)(void *);
    void *arg;
    char name[16]; /* Linux's limit */
    pthread_mutex_t mutex;
    pthread_cond_t wake;
    bool woken;
    char fault_stack[FAULT_STACK_SIZE];
};

static _Thread_local Thread *self;

static void thread_free(Thread *t)
{
    pthread_cond_destroy(&t->wake);
    pthread_mutex_destroy(&t->mutex);
    free(t);
}

static void *start(void *arg)
{
    self = arg;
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
