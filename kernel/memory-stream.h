/* Streams that are a queue in memory, pipes included: for the modules that create them when a
 * program asks. Full description: doc/internals/memory-stream.md */
#ifndef MEMORY_STREAM_H
#define MEMORY_STREAM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"
#include "resolver/resource.h"

#define MEMORY_STREAM_MAX (1024 * 1024) /* the largest queue */

/* ---- For the module that owns it ---- */

typedef struct {
    bool everyone; /* each reader gets everything; otherwise each message goes to one */
    bool pipe;     /* ends with its last writer. Not with everyone */
    bool keep;     /* everyone: a new reader starts with what is still kept */
    size_t message; /* the largest; 0: plain bytes */
    size_t queue;   /* bytes; 0: STREAM_QUEUE_SIZE. At most MEMORY_STREAM_MAX */
    /* Asked before each message goes in, and again each time that a writer who waits for room tries. Without
     * the stream's lock. *keep false: it isn't kept, and its writer gets OK. An error goes to the writer.
     * NULL: all are kept. Not with plain bytes. */
    Error (*check)(void *owner, const void *message, size_t size, bool *keep);
    /* Called after each message that was kept is in, without the stream's lock. A reader may have it already. NULL:
     * nobody wants to know. Not with plain bytes. */
    void (*arrived)(void *owner, const void *message, size_t size);
    void *owner; /* only for these two */
} MemoryStreamOptions;

/* ERROR_BAD_REQUEST: options that make no sense together, or a message larger than the queue. */
Error memory_stream_check(const MemoryStreamOptions *options);

/* What memory_stream_check says.
 * ERROR_NO_MEMORY: it would leave less than MEMORY_KEPT_FREE. Then *resource is NULL. */
Error memory_stream_create(const MemoryStreamOptions *options, Resource **resource);

/* The owner's open is about to give it. Called with the lock that covers finding it, so that it
 * isn't removed in between. */
void memory_stream_use(Resource *resource);

/* Nobody finds it any more. Who has it open goes on; it is freed with its last user. */
void memory_stream_remove(Resource *resource);

/* The same, because its owner is gone. A pipe goes on until its last writer; of any other stream each
 * read and write is ERROR_GONE from now on, also those that wait, and what wasn't read is lost. */
void memory_stream_end(Resource *resource);

/* Whether a message with exactly these bytes, at most 64, waits to be read. Only for one of messages, and not
 * with everyone. */
bool memory_stream_has(Resource *resource, const void *message, size_t size);

/* Whether nothing waits to be read. Not with everyone. */
bool memory_stream_is_empty(Resource *resource);

/* ---- For stream.c ---- */

bool is_memory_stream(const Resource *resource);

/* Around the life of each Stream: who reads and who writes a pipe. *position: where to start. */
void memory_stream_join(Resource *resource, unsigned how, uint64_t *position);
void memory_stream_leave(Resource *resource, unsigned how);

/* The resource's write, with who sends it: ERROR_BAD_REQUEST if that has SENDER_SIZE or more. */
Error memory_stream_write(Resource *resource, const char *sender, const void *from, size_t size,
                          size_t *written);

#endif
