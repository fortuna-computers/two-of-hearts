#include <stdatomic.h>
#include <stdlib.h>

#include "pc.h"
#include "platform.h"

#define MEMORY_LIMIT (MEMORY_MB * 1024u * 1024)

/* Before each block. Its alignment keeps the block's at 16 bytes. */
typedef struct {
    _Alignas(16) size_t size;
} Header;

static atomic_size_t used;

bool memory_reserve(size_t size)
{
    if (size > MEMORY_LIMIT)
        return false;
    if (atomic_fetch_add(&used, size) + size > MEMORY_LIMIT) {
        atomic_fetch_sub(&used, size);
        return false;
    }
    return true;
}

void memory_release(size_t size)
{
    atomic_fetch_sub(&used, size);
}

void *mem_alloc(size_t size)
{
    check_no_irq_lock("mem_alloc");
    if (!memory_reserve(size))
        return NULL;

    Header *h = malloc(sizeof *h + size);
    if (!h) {
        memory_release(size);
        return NULL;
    }
    h->size = size;
    return h + 1;
}

void mem_free(void *p)
{
    check_no_irq_lock("mem_free");
    if (!p)
        return;

    Header *h = (Header *)p - 1;
    memory_release(h->size);
    free(h);
}
