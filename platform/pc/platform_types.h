/* The PC's locks. The owner is kept only to catch misuse. */
#ifndef PLATFORM_TYPES_H
#define PLATFORM_TYPES_H

#include <pthread.h>

typedef struct {
    pthread_mutex_t mutex;
    _Atomic(const void *) owner; /* NULL when free */
} Lock;

typedef struct {
    pthread_mutex_t mutex;
    _Atomic(const void *) owner;
} IrqLock;

#endif
