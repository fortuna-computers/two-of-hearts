#include "memory-block.h"

#include <stdatomic.h>
#include <string.h>

#include "platform.h"
#include "platform_limits.h"
#include "resolver/db-node.h"

/* The memory is freed by whoever finds that the other half is over: its users, or its owner. */
enum { USED = 1, REMOVED = 2 };

typedef struct {
    Resource resource; /* first */
    atomic_uint state;
    Lock lock; /* covers all below. Who mapped it uses the bytes without it */
    char *bytes; /* at least 1, so that a map never gives NULL */
    size_t size;
} MemoryBlock;

static char *allocate(uint64_t size)
{
    NodeLimit limit = { .keep_free = MEMORY_KEPT_FREE };

    if (size > SIZE_MAX)
        return NULL;
    return node_memory(&limit, size ? (size_t)size : 1);
}

/* With the lock. Nobody has it mapped: the resolver sees to that. */
static Error set_size(MemoryBlock *b, uint64_t size)
{
    if (size == b->size)
        return OK;
    char *bytes = allocate(size);
    if (!bytes && size > b->size)
        return ERROR_NO_MEMORY;
    if (bytes) {
        size_t kept = size < b->size ? (size_t)size : b->size;

        memcpy(bytes, b->bytes, kept);
        memset(bytes + kept, 0, (size_t)size - kept);
        mem_free(b->bytes);
        b->bytes = bytes;
    } /* else it stays in the larger memory */
    b->size = (size_t)size;
    return OK;
}

/* ---- The functions of the resource ---- */

static Error read_at(Resource *resource, uint64_t position, void *to, size_t size, size_t *got)
{
    MemoryBlock *b = (MemoryBlock *)resource;

    *got = 0;
    lock(&b->lock);
    if (position < b->size) {
        size_t left = b->size - (size_t)position;

        *got = size < left ? size : left;
        memcpy(to, b->bytes + position, *got);
    }
    unlock(&b->lock);
    return OK;
}

static Error write_at(Resource *resource, uint64_t position, const void *from, size_t size,
                      size_t *written)
{
    MemoryBlock *b = (MemoryBlock *)resource;
    Error e = OK;

    *written = 0;
    if (size == 0)
        return OK;
    lock(&b->lock);
    if (position + size > b->size)
        e = set_size(b, position + size);
    if (e == OK) {
        memcpy(b->bytes + position, from, size);
        *written = size;
    }
    unlock(&b->lock);
    return e;
}

static Error get_size(Resource *resource, uint64_t *size)
{
    MemoryBlock *b = (MemoryBlock *)resource;

    lock(&b->lock);
    *size = b->size;
    unlock(&b->lock);
    return OK;
}

static Error resize(Resource *resource, uint64_t size)
{
    MemoryBlock *b = (MemoryBlock *)resource;

    lock(&b->lock);
    Error e = set_size(b, size);
    unlock(&b->lock);
    return e;
}

static Error map(Resource *resource, void **memory)
{
    MemoryBlock *b = (MemoryBlock *)resource;

    lock(&b->lock);
    *memory = b->bytes;
    unlock(&b->lock);
    return OK;
}

/* ---- Its life ---- */

static void free_block(MemoryBlock *b)
{
    mem_free(b->bytes);
    mem_free(b);
}

static void close_block(Resource *resource)
{
    MemoryBlock *b = (MemoryBlock *)resource;

    if (atomic_fetch_and(&b->state, ~(unsigned)USED) & REMOVED)
        free_block(b);
}

Error memory_block_create(size_t size, Resource **resource)
{
    MemoryBlock *b = mem_alloc(sizeof *b);
    char *bytes = allocate(size);

    *resource = NULL;
    if (!b || !bytes) {
        mem_free(bytes);
        mem_free(b);
        return ERROR_NO_MEMORY;
    }
    memset(bytes, 0, size);
    *b = (MemoryBlock){
        .resource = { .type = RESOURCE_BLOCK, .read_at = read_at, .write_at = write_at,
                      .size = get_size, .resize = resize, .map = map, .close = close_block },
        .bytes = bytes,
        .size = size,
    };
    lock_init(&b->lock);
    *resource = &b->resource;
    return OK;
}

void memory_block_use(Resource *resource)
{
    atomic_fetch_or(&((MemoryBlock *)resource)->state, USED);
}

void memory_block_remove(Resource *resource)
{
    MemoryBlock *b = (MemoryBlock *)resource;

    if (!(atomic_fetch_or(&b->state, REMOVED) & USED))
        free_block(b);
}
