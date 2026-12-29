#include "resolver/mapping.h"

#include <string.h>

#include "kernel.h"
#include "platform_limits.h"

#define PIECE_SIZE 4096 /* what a save compares, and writes, at once */

/* ---- Mapping ---- */

void *mapping_memory(size_t size)
{
    size_t free = mem_free_size();

    if (free < size || free - size < MEMORY_KEPT_FREE)
        return NULL;
    void *memory = mem_alloc_area(&size);
    if (memory && mem_free_size() < MEMORY_KEPT_FREE) { /* the area is larger */
        mem_free(memory);
        return NULL;
    }
    return memory;
}

/* After the file there is room for one piece, so that a save never fails for lack of memory. */
static Error read_file(Resource *file, size_t size, void **memory)
{
    size_t got = 0;
    Error e = OK;

    if (size > SIZE_MAX - PIECE_SIZE)
        return ERROR_NO_MEMORY;
    char *bytes = mapping_memory(size + PIECE_SIZE);
    if (!bytes)
        return ERROR_NO_MEMORY;
    for (size_t at = 0; at < size && e == OK; at += got) {
        got = 0;
        e = file->read_at(file, at, bytes + at, size - at, &got);
        if (e == OK && got == 0) /* it has less than its size */
            e = ERROR_FILE_DAMAGED;
    }
    if (e != OK) {
        mem_free(bytes);
        return e;
    }
    *memory = bytes;
    return OK;
}

/* With the lock. */
static Error start(Mapping *m, Resource *resource)
{
    bool is_file = !resource->map;
    void *memory = NULL;
    uint64_t size;

    if (!resource->size || (is_file && (resource->type != RESOURCE_FILE || !resource->read_at)))
        return ERROR_NOT_SUPPORTED;
    Error e = resource->size(resource, &size);
    if (e != OK)
        return e;
    if (size > SIZE_MAX)
        return ERROR_NO_MEMORY;
    e = is_file ? read_file(resource, (size_t)size, &memory) : resource->map(resource, &memory);
    if (e != OK)
        return e;
    if (!memory)
        kernel_crash("block_map: the module said ok and gave no memory");
    m->memory = memory;
    m->size = (size_t)size;
    m->is_file = is_file;
    m->may_differ = false;
    return OK;
}

Error mapping_join(Mapping *m, Resource *resource, bool may_write)
{
    lock(&m->lock);
    Error e = m->memory ? OK : start(m, resource);
    if (e == OK) {
        m->blocks++;
        m->may_differ |= may_write;
    }
    unlock(&m->lock);
    return e;
}

bool mapping_must_save(const Mapping *m)
{
    return m->blocks == 1 && m->is_file && m->may_differ;
}

void mapping_leave(Mapping *m)
{
    void *unused = NULL;

    lock(&m->lock);
    if (--m->blocks == 0) {
        if (m->is_file)
            unused = m->memory;
        m->memory = NULL;
    }
    unlock(&m->lock);
    mem_free(unused);
}

/* ---- Saving ---- */

static Error save_piece(Mapping *m, Resource *file, size_t at)
{
    const char *piece = (const char *)m->memory + at;
    char *old = (char *)m->memory + m->size;
    size_t size = m->size - at < PIECE_SIZE ? m->size - at : PIECE_SIZE, got = 0, written = 0;
    Error e = file->read_at(file, at, old, size, &got);

    if (e != OK || (got == size && memcmp(piece, old, size) == 0))
        return e;
    if (!file->write_at)
        return ERROR_NOT_SUPPORTED;
    e = file->write_at(file, at, piece, size, &written);
    if (e == OK && written != size)
        kernel_crash("mapping_save: the module said ok, and took %zu bytes of %zu", written, size);
    return e;
}

/* Without the lock, so that who reads needn't wait for the disk: only who has the turn changes the
 * memory, besides those with the pointer, whom no lock stops. */
Error mapping_save(Mapping *m, Resource *file)
{
    Error e = OK;

    if (m->may_differ)
        for (size_t at = 0; at < m->size && e == OK; at += PIECE_SIZE)
            e = save_piece(m, file, at);
    if (e == OK && file->flush)
        e = file->flush(file);
    return e;
}

/* ---- The calls ---- */

bool mapping_has_file(Mapping *m)
{
    lock(&m->lock);
    bool has = m->memory && m->is_file;
    unlock(&m->lock);
    return has;
}

bool mapping_forbids_size(const Mapping *m, uint64_t size)
{
    return m->memory && size != m->size;
}

bool mapping_read(Mapping *m, uint64_t position, void *to, size_t size, size_t *got)
{
    lock(&m->lock);
    bool has = m->memory && m->is_file;
    if (has) {
        size_t left = position < m->size ? m->size - (size_t)position : 0;

        *got = size < left ? size : left;
        memcpy(to, (const char *)m->memory + (left ? position : 0), *got);
    }
    unlock(&m->lock);
    return has;
}

bool mapping_write(Mapping *m, uint64_t position, const void *from, size_t size)
{
    lock(&m->lock);
    bool has = m->memory && m->is_file;
    if (has && size > 0) {
        memcpy((char *)m->memory + position, from, size);
        m->may_differ = true;
    }
    unlock(&m->lock);
    return has;
}
