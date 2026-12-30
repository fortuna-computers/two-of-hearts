/* A queue of things of one size, in memory that its user gives, such as the keys that a module
 * keeps until somebody reads them. It has no lock: its user's covers it, so that it works with an
 * IrqLock too. Full description: doc/internals/utilities.md */
#ifndef UTILITIES_QUEUE_H /* QUEUE_H is of FreeRTOS */
#define UTILITIES_QUEUE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t *memory;
    size_t item_size, capacity; /* in items */
    size_t first, count;
} Queue;

/* memory: capacity * item_size bytes, which stay. */
void queue_init(Queue *queue, void *memory, size_t item_size, size_t capacity);

/* False: it is full, and nothing changed. */
bool queue_add(Queue *queue, const void *item);

/* The newest one, to be changed where it is, or NULL. Good until the next call. */
void *queue_last(const Queue *queue);

/* The oldest one. False: it is empty. item can be NULL, to throw it away. */
bool queue_take(Queue *queue, void *item);

#endif
