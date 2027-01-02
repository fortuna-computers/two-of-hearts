/* posix.1: how a thread is to be, and its name. */
#include "threads.h"

#include <limits.h>
#include <sched.h>
#include <string.h>

_Static_assert(sizeof(ThreadAttributes) <= sizeof(pthread_attr_t) &&
               _Alignof(ThreadAttributes) <= _Alignof(pthread_attr_t), "no room");

static const ThreadAttributes usual = { .stack_size = STACK_USUAL };

static ThreadAttributes *inside(const pthread_attr_t *attributes)
{
    return (ThreadAttributes *)(uintptr_t)attributes;
}

ThreadAttributes attributes_of(const pthread_attr_t *given)
{
    return given ? *inside(given) : usual;
}

PUBLIC int pthread_attr_init(pthread_attr_t *attributes)
{
    *inside(attributes) = usual;
    return 0;
}

PUBLIC int pthread_attr_destroy(pthread_attr_t *attributes)
{
    (void)attributes;
    return 0;
}

PUBLIC int pthread_attr_setdetachstate(pthread_attr_t *attributes, int detached)
{
    if (detached != PTHREAD_CREATE_JOINABLE && detached != PTHREAD_CREATE_DETACHED)
        return EINVAL;
    inside(attributes)->detached = detached;
    return 0;
}

PUBLIC int pthread_attr_getdetachstate(const pthread_attr_t *attributes, int *detached)
{
    *detached = inside(attributes)->detached;
    return 0;
}

/* ---- The stack ---- */

/* One under STACK_LEAST gets that much. */
PUBLIC int pthread_attr_setstacksize(pthread_attr_t *attributes, size_t size)
{
    if (size < PTHREAD_STACK_MIN || size > STACK_MOST)
        return EINVAL;
    inside(attributes)->stack_size = size;
    inside(attributes)->stack = NULL;
    return 0;
}

PUBLIC int pthread_attr_getstacksize(const pthread_attr_t *restrict attributes, size_t *restrict size)
{
    *size = inside(attributes)->stack_size;
    return 0;
}

PUBLIC int pthread_attr_setstack(pthread_attr_t *attributes, void *stack, size_t size)
{
    if (!stack || size < STACK_LEAST || size > STACK_MOST)
        return EINVAL;
    inside(attributes)->stack = stack;
    inside(attributes)->stack_size = size;
    return 0;
}

PUBLIC int pthread_attr_getstack(const pthread_attr_t *restrict attributes, void **restrict stack, size_t *restrict size)
{
    *stack = inside(attributes)->stack;
    *size = inside(attributes)->stack_size;
    return 0;
}

/* Only kept: nothing guards a stack (check_stack in thread.c). */
PUBLIC int pthread_attr_setguardsize(pthread_attr_t *attributes, size_t size)
{
    inside(attributes)->guard_size = size;
    return 0;
}

PUBLIC int pthread_attr_getguardsize(const pthread_attr_t *restrict attributes, size_t *restrict size)
{
    *size = inside(attributes)->guard_size;
    return 0;
}

/* ---- Its turn: there is one policy, with one priority ---- */

PUBLIC int pthread_attr_setscope(pthread_attr_t *attributes, int scope)
{
    (void)attributes;
    return scope == PTHREAD_SCOPE_SYSTEM ? 0 : scope == PTHREAD_SCOPE_PROCESS ? ENOTSUP : EINVAL;
}

PUBLIC int pthread_attr_getscope(const pthread_attr_t *restrict attributes, int *restrict scope)
{
    (void)attributes;
    *scope = PTHREAD_SCOPE_SYSTEM;
    return 0;
}

PUBLIC int pthread_attr_setschedpolicy(pthread_attr_t *attributes, int policy)
{
    (void)attributes;
    return policy == SCHED_OTHER ? 0 : policy == SCHED_FIFO || policy == SCHED_RR ? ENOTSUP : EINVAL;
}

PUBLIC int pthread_attr_getschedpolicy(const pthread_attr_t *restrict attributes, int *restrict policy)
{
    (void)attributes;
    *policy = SCHED_OTHER;
    return 0;
}

PUBLIC int pthread_attr_setschedparam(pthread_attr_t *restrict attributes, const struct sched_param *restrict wanted)
{
    (void)attributes;
    return wanted->sched_priority == 0 ? 0 : EINVAL;
}

PUBLIC int pthread_attr_getschedparam(const pthread_attr_t *restrict attributes, struct sched_param *restrict now)
{
    (void)attributes;
    now->sched_priority = 0;
    return 0;
}

/* Only kept: both are the same. */
PUBLIC int pthread_attr_setinheritsched(pthread_attr_t *attributes, int inherits)
{
    if (inherits != PTHREAD_INHERIT_SCHED && inherits != PTHREAD_EXPLICIT_SCHED)
        return EINVAL;
    inside(attributes)->inherits = inherits;
    return 0;
}

PUBLIC int pthread_attr_getinheritsched(const pthread_attr_t *restrict attributes, int *restrict inherits)
{
    *inherits = inside(attributes)->inherits;
    return 0;
}

/* ---- Of a thread that runs ---- */

PUBLIC int pthread_getattr_np(pthread_t number, pthread_attr_t *attributes)
{
    guard();

    const PosixThread *thread = find_thread(number);

    if (thread)
        *inside(attributes) = (ThreadAttributes){
            .stack = thread->stack,
            .stack_size = thread->stack_size,
            .guard_size = thread->guard_size,
            .detached = thread->detached ? PTHREAD_CREATE_DETACHED : PTHREAD_CREATE_JOINABLE,
        };
    unguard();
    return thread ? 0 : ESRCH;
}

/* Only the library knows it: the kernel's lists and its log have the program's. */
PUBLIC int pthread_setname_np(pthread_t number, const char *name)
{
    if (strlen(name) >= THREAD_NAME_SIZE)
        return ERANGE;
    guard();

    PosixThread *thread = find_thread(number);

    if (thread)
        strcpy(thread->name, name);
    unguard();
    return thread ? 0 : ESRCH;
}

PUBLIC int pthread_getname_np(pthread_t number, char *name, size_t size)
{
    char kept[THREAD_NAME_SIZE];

    guard();

    const PosixThread *thread = find_thread(number);

    if (thread)
        strcpy(kept, thread->name);
    unguard();
    if (!thread)
        return ESRCH;
    if (strlen(kept) >= size)
        return ERANGE;
    strcpy(name, kept);
    return 0;
}
