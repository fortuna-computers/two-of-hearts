/* res2h: blocks. Each function is one call of the kernel: doc/internals/calls.md. */
#include "res2h.h"

#include "calls.h"
#include "position.h"

Error res2h_block_open(const char *path, unsigned how, Block **block)
{
    return (Error)kernel_call(CALL_BLOCK_OPEN, (long)path, (long)how, (long)block, 0, 0, 0);
}

Error res2h_block_from_stream(Stream *stream, Block **block)
{
    return (Error)kernel_call(CALL_BLOCK_FROM_STREAM, (long)stream, (long)block, 0, 0, 0, 0);
}

Error res2h_block_close(Block *block)
{
    return (Error)kernel_call(CALL_BLOCK_CLOSE, (long)block, 0, 0, 0, 0, 0);
}

Error res2h_block_read(Block *block, uint64_t position, void *to, size_t size, size_t *got)
{
    return (Error)kernel_call(CALL_BLOCK_READ, (long)block, low_half(position), high_half(position),
                              (long)to, (long)size, (long)got);
}

Error res2h_block_write(Block *block, uint64_t position, const void *from, size_t size, size_t *written)
{
    return (Error)kernel_call(CALL_BLOCK_WRITE, (long)block, low_half(position), high_half(position),
                              (long)from, (long)size, (long)written);
}

Error res2h_block_size(Block *block, uint64_t *size)
{
    return (Error)kernel_call(CALL_BLOCK_SIZE, (long)block, (long)size, 0, 0, 0, 0);
}

Error res2h_block_resize(Block *block, uint64_t size)
{
    return (Error)kernel_call(CALL_BLOCK_RESIZE, (long)block, low_half(size), high_half(size), 0, 0, 0);
}

Error res2h_block_map(Block *block, void **memory)
{
    return (Error)kernel_call(CALL_BLOCK_MAP, (long)block, (long)memory, 0, 0, 0, 0);
}
