/* Blocks, for the kernel and programs: files, what modules give as a block, and the text of
 * databases. */
#include "block.h"

#include <stdatomic.h>

#include "platform.h"
#include "resolver/bytes.h"
#include "resolver/stream-share.h"

#define CLOSE_MS 1 /* between two looks at the calls that block_close waits for */

struct Block {
    OpenResource *open;
    Draft *draft; /* of a database, a file's too; or NULL */
    unsigned how;
    bool mapped;       /* used with the turn to write, or by block_close */
    atomic_uint calls; /* inside it now */
};

/* ---- Opening and closing ---- */

static Error check_type(OpenResource *open)
{
    Resource *resource;
    Error e = resolver_begin(open, &resource);

    if (e != OK)
        return e;
    if (resource->type != RESOURCE_FILE && resource->type != RESOURCE_BLOCK &&
        resource->type != RESOURCE_DATABASE)
        e = ERROR_WRONG_TYPE;
    resolver_end(open);
    return e;
}

Error block_open(const char *path, unsigned how, Block **block)
{
    OpenResource *open;
    Draft *draft;

    *block = NULL;
    if (how & OPEN_END)
        return ERROR_BAD_REQUEST;
    Block *b = mem_alloc(sizeof *b);
    if (!b)
        return ERROR_NO_MEMORY;
    Error e = bytes_find(path, how, &open);
    if (e != OK) {
        mem_free(b);
        return e;
    }
    e = check_type(open);
    if (e == OK)
        e = bytes_open(open, how, &draft);
    if (e != OK) {
        resolver_close(open);
        mem_free(b);
        return e;
    }
    *b = (Block){ .open = open, .draft = draft, .how = how };
    *block = b;
    return OK;
}

Error block_from_stream(Stream *stream, Block **block)
{
    Block *b = mem_alloc(sizeof *b);

    *block = NULL;
    if (!b)
        return ERROR_NO_MEMORY;
    *b = (Block){ 0 };
    Error e = stream_share_file(stream, &b->open, &b->how);
    if (e != OK) {
        mem_free(b);
        return e;
    }
    *block = b;
    return OK;
}

static Error end_block(Block *b, bool save)
{
    Error e = OK;

    while (atomic_load(&b->calls) > 0)
        thread_sleep(CLOSE_MS);
    if (b->mapped)
        e = bytes_unmap(b->open);
    else if (b->draft && save)
        e = draft_save(b->open, b->draft, &(int){ 0 });
    bytes_close(b->open, b->how, b->draft);
    resolver_close(b->open);
    mem_free(b);
    return e;
}

Error block_close(Block *b)
{
    return end_block(b, true);
}

Error block_abandon(Block *b)
{
    return end_block(b, false);
}

/* Around each call. After leave the block may be gone. */
static void enter(Block *b)
{
    atomic_fetch_add(&b->calls, 1);
}

static Error leave(Block *b, Error e)
{
    atomic_fetch_sub(&b->calls, 1);
    return e;
}

/* ---- The calls ---- */

OpenResource *block_resource(const Block *b)
{
    return b->open;
}

Error block_read(Block *b, uint64_t position, void *to, size_t size, size_t *got)
{
    size_t count = 0;
    Error e = ERROR_BAD_REQUEST;

    enter(b);
    if (to || size == 0)
        e = bytes_read(b->open, b->draft, position, to ? to : &(char){ 0 }, size, &count);
    if (got)
        *got = count;
    return leave(b, e);
}

Error block_write(Block *b, uint64_t position, const void *from, size_t size, size_t *written)
{
    size_t count = 0;
    Error e;

    enter(b);
    if (!from && size > 0)
        e = ERROR_BAD_REQUEST;
    else if (!(b->how & OPEN_WRITE))
        e = ERROR_FILE_READ_ONLY;
    else
        e = bytes_write(b->open, b->draft, &position, from ? from : "", size, &count);
    if (written)
        *written = count;
    return leave(b, e);
}

Error block_size(Block *b, uint64_t *size)
{
    enter(b);
    return leave(b, bytes_size(b->open, b->draft, size));
}

Error block_info(Block *b, Details *details)
{
    enter(b);
    return leave(b, resource_info(b->open, b->draft, details));
}

bool block_may_write(const Block *b)
{
    return b->how & OPEN_WRITE;
}

Error block_resize(Block *b, uint64_t size)
{
    enter(b);
    return leave(b, b->how & OPEN_WRITE ? bytes_resize(b->open, b->draft, size)
                                        : ERROR_FILE_READ_ONLY);
}

Error block_flush(Block *b, int *bad_line)
{
    enter(b);
    return leave(b, bytes_flush(b->open, b->draft, b->how & OPEN_WRITE, bad_line));
}

Error block_map(Block *b, void **memory)
{
    *memory = NULL;
    enter(b);
    return leave(b, bytes_map(b->open, b->how & OPEN_WRITE, &b->mapped, memory));
}
