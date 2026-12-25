#include <stdatomic.h>
#include <stdlib.h>

#include "pc.h"
#include "platform.h"

/* As much as the Nano has, so that running out can be tested. */
#define MEMORY_LIMIT (32u * 1024 * 1024)

/* Before each block. Its alignment keeps the block's at 16 bytes. */
typedef struct {
    _Alignas(16) size_t size;
} Header;

static atomic_size_t used;

void *mem_alloc(size_t size)
{
    check_no_irq_lock("mem_alloc");
    if (size > MEMORY_LIMIT)
        return NULL;
    if (atomic_fetch_add(&used, size) + size > MEMORY_LIMIT) {
        atomic_fetch_sub(&used, size);
        return NULL;
    }

    Header *h = malloc(sizeof *h + size);
    if (!h) {
        atomic_fetch_sub(&used, size);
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
    atomic_fetch_sub(&used, h->size);
    free(h);
}
