/* What programs have mapped of something that is open: a module's own memory, or a file that was
 * read into memory. Only for bytes.c, for db-file.c, which refuses a mapped file, and for memory-block.c,
 * whose memory can be mapped.
 * Full description: doc/internals/block.md "Mapping"
 *
 * "With the turn": only by who has the turn to write (waits.h), between resolver_begin and
 * resolver_end. */
#ifndef MAPPING_H
#define MAPPING_H

#include "platform.h"
#include "resolver/resource.h"

/* One in each OpenResource, since the memory stays when the device goes away. All zeros and
 * lock_init to begin with. */
typedef struct {
    Lock lock;       /* covers the rest, which changes only with the turn too, and the copies of calls */
    void *memory;    /* NULL: nobody has it mapped */
    size_t size;
    unsigned blocks; /* those that mapped it */
    bool is_file;    /* the memory is ours, and the calls use it in place of the file */
    bool may_differ; /* from the file: somebody could write, or did */
} Mapping;

/* New memory that programs can map, also with memory protection. NULL: it would leave less than
 * MEMORY_KEPT_FREE. */
void *mapping_memory(size_t size);

/* One more Block, which may write or not. The first one reads the file. With the turn. */
Error mapping_join(Mapping *mapping, Resource *resource, bool may_write);

/* Is this the only Block, and is there something to save? Then mapping_save comes before
 * mapping_leave. With the turn, but also when the device is gone. */
bool mapping_must_save(const Mapping *mapping);

/* One less. The last one frees the memory. With the turn, but also when the device is gone. */
void mapping_leave(Mapping *mapping);

/* Writes to the file the pieces that differ, and flushes it. With the turn. */
Error mapping_save(Mapping *mapping, Resource *resource);

/* Is there a file in memory? Without the turn it may have changed when this returns. */
bool mapping_has_file(Mapping *mapping);

/* Would this size be another, while somebody has it mapped? With the turn or with the lock. */
bool mapping_forbids_size(const Mapping *mapping, uint64_t size);

/* The calls on a file that is in memory; false if none is. A write is with the turn, and inside
 * its size. */
bool mapping_read(Mapping *mapping, uint64_t position, void *to, size_t size, size_t *got);
bool mapping_write(Mapping *mapping, uint64_t position, const void *from, size_t size);

#endif
