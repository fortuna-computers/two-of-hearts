/* The calls for blocks. What is read and written goes straight between the program's memory and the
 * module, as in calls-streams.c. A position of 64 bits comes in two halves, the low one first, since a
 * value of the gate has 32 bits on the board. */
#include "block.h"

#include "calls.h"
#include "handles.h"
#include "program-memory.h"

static uint64_t join(long low, long high)
{
    return (uint64_t)(uint32_t)high << 32 | (uint32_t)low;
}

Error process_block_open(Process *process, const char *path, unsigned how, long *handle)
{
    Block *block;
    Error e = block_open(path, how, &block);

    *handle = 0;
    if (e == OK && (e = handle_add(process, HANDLE_BLOCK, block, path, handle)) != OK)
        block_close(block);
    return error_for_program(e);
}

long call_block_open(Process *process, const long args[6])
{
    long *to = (long *)args[2], handle = 0;
    Error e;
    char *path = copy_path_in(process, (const char *)args[0], &e);

    if (path)
        e = process_block_open(process, path, (unsigned)args[1], &handle);
    mem_free(path);
    /* If the address is bad, the program ends, and with it the handle. */
    copy_out(process, to, &handle, sizeof handle);
    return error_for_program(e);
}

long call_block_from_stream(Process *process, const long args[6])
{
    long handle = 0;
    void *stream;
    Block *block;
    Error e = handle_begin(process, args[0], HANDLE_STREAM, &stream);

    if (e == OK) {
        e = block_from_stream(stream, &block);
        if (e == OK && (e = handle_add(process, HANDLE_BLOCK, block, handle_path(process, args[0]),
                                       &handle)) != OK)
            block_close(block);
        handle_end(process, args[0]);
    }
    copy_out(process, (long *)args[1], &handle, sizeof handle); /* as in block_open */
    return error_for_program(e);
}

long call_block_close(Process *process, const long args[6])
{
    return process_close(process, args[0], HANDLE_BLOCK);
}

Error process_block_read(Process *process, long handle, uint64_t position, void *to, size_t size,
                         size_t *got)
{
    void *block;
    Error e = handle_begin(process, handle, HANDLE_BLOCK, &block);

    *got = 0;
    if (e == OK) {
        e = block_read(block, position, to, size, got);
        handle_end(process, handle);
    }
    return error_for_program(e);
}

long call_block_read(Process *process, const long args[6])
{
    void *to = (void *)args[3];
    size_t size = (size_t)args[4], *got_to = (size_t *)args[5], got;

    if (!process_memory_ok(process, to, size, true))
        return 0;
    Error e = process_block_read(process, args[0], join(args[1], args[2]), to, size, &got);
    if (got_to)
        copy_out(process, got_to, &got, sizeof got);
    return e;
}

Error process_block_write(Process *process, long handle, uint64_t position, const void *from,
                          size_t size, size_t *written)
{
    void *block;
    Error e = handle_begin(process, handle, HANDLE_BLOCK, &block);

    *written = 0;
    if (e == OK) {
        e = block_write(block, position, from, size, written);
        handle_end(process, handle);
    }
    return error_for_program(e);
}

long call_block_write(Process *process, const long args[6])
{
    const void *from = (const void *)args[3];
    size_t size = (size_t)args[4], *written_to = (size_t *)args[5], written;

    if (!process_memory_ok(process, from, size, false))
        return 0;
    Error e = process_block_write(process, args[0], join(args[1], args[2]), from, size, &written);
    if (written_to)
        copy_out(process, written_to, &written, sizeof written);
    return e;
}

Error process_block_size(Process *process, long handle, uint64_t *size)
{
    void *block;
    Error e = handle_begin(process, handle, HANDLE_BLOCK, &block);

    *size = 0;
    if (e == OK) {
        e = block_size(block, size);
        handle_end(process, handle);
    }
    return error_for_program(e);
}

long call_block_size(Process *process, const long args[6])
{
    uint64_t size;
    Error e = process_block_size(process, args[0], &size);

    if (e == OK)
        copy_out(process, (uint64_t *)args[1], &size, sizeof size);
    return e;
}

Error process_block_resize(Process *process, long handle, uint64_t size)
{
    void *block;
    Error e = handle_begin(process, handle, HANDLE_BLOCK, &block);

    if (e == OK) {
        e = block_resize(block, size);
        handle_end(process, handle);
    }
    return error_for_program(e);
}

long call_block_resize(Process *process, const long args[6])
{
    return process_block_resize(process, args[0], join(args[1], args[2]));
}

long call_block_map(Process *process, const long args[6])
{
    void *memory = NULL, *block;
    uint64_t size;
    Error e = handle_begin(process, args[0], HANDLE_BLOCK, &block);

    if (e == OK) {
        e = block_map(block, &memory);
        if (e == OK)
            e = block_size(block, &size); /* it can't change any more */
        if (e == OK)
            e = handle_add_memory(process, args[0], memory, (size_t)size, block_may_write(block));
        handle_end(process, args[0]);
    }
    if (e != OK)
        memory = NULL;
    copy_out(process, (void **)args[1], &memory, sizeof memory);
    return error_for_program(e);
}
