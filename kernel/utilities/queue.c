#include "queue.h"

#include <string.h>

void queue_init(Queue *q, void *memory, size_t item_size, size_t capacity)
{
    *q = (Queue){ .memory = memory, .item_size = item_size, .capacity = capacity };
}

bool queue_add(Queue *q, const void *item)
{
    if (q->count == q->capacity)
        return false;
    memcpy(q->memory + (q->first + q->count) % q->capacity * q->item_size, item, q->item_size);
    q->count++;
    return true;
}

bool queue_take(Queue *q, void *item)
{
    if (q->count == 0)
        return false;
    if (item)
        memcpy(item, q->memory + q->first * q->item_size, q->item_size);
    q->first = (q->first + 1) % q->capacity;
    q->count--;
    return true;
}
