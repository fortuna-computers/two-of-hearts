/* What the kernel asks of the platform it runs on: threads, locks, time, memory.
 * Each folder of platform/ implements it. Full description: doc/internals/platform.md */
#ifndef PLATFORM_H
#define PLATFORM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "platform_types.h" /* Lock and IrqLock, from the platform's folder */

#define FOREVER UINT32_MAX
enum { PRIORITY_LOW = 1, PRIORITY_NORMAL, PRIORITY_HIGH };

typedef struct Thread Thread;

/* The stack is in bytes. NULL if there is no memory. The Thread is invalid once run returns. */
Thread *thread_create(const char *name, void (*run)(void *), void *arg,
                      size_t stack, int priority);

/* NULL in a thread that thread_create didn't make. */
Thread *thread_self(void);

/* True if woken, false if the time ran out. A wake that came before counts, once; it may be
 * left over from an earlier wait, so check again, in a loop, what you were waiting for. */
bool thread_sleep(uint32_t ms);

/* From threads and interrupts, but not while holding an irq_lock. */
void thread_wake(Thread *t);

/* Not recursive, not from interrupts. */
void lock_init(Lock *l);
void lock(Lock *l);
void unlock(Lock *l);

/* For data shared with interrupts: a few instructions on plain memory, and no other call of
 * this interface until irq_unlock. */
void irq_lock_init(IrqLock *l);
void irq_lock(IrqLock *l);
void irq_unlock(IrqLock *l);

/* Since the start; never goes back. */
uint64_t time_now_us(void);

/* NULL when there isn't enough. Aligned to 16 bytes, contents undefined. */
void *mem_alloc(size_t size);
void mem_free(void *p);

void random_bytes(void *buf, size_t size);

/* Works after a crash too: takes no lock and allocates nothing. */
void console_write(const char *text, size_t size);

_Noreturn void platform_restart(void);

/* The end after a crash. */
_Noreturn void platform_halt(void);

#endif
