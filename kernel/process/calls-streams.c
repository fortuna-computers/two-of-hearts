/* The calls for streams. What is read and written goes straight between the program's memory and the
 * module, without a copy: it is only data, so it doesn't matter if another thread changes it. */
#include "stream.h"

#include <stdio.h>

#include "calls.h"
#include "handles.h"
#include "program-memory.h"

long call_stream_open(Process *process, const long args[6])
{
    long *to = (long *)args[2], handle = 0;
    Stream *stream;
    Error e;
    char *path = copy_path_in(process, (const char *)args[0], &e);

    if (path) {
        e = stream_open(path, (unsigned)args[1], &stream, (uint32_t)args[3]);
        if (e == OK && (e = handle_add(process, HANDLE_STREAM, stream, path, &handle)) != OK)
            stream_close(stream);
        mem_free(path);
    }
    /* If the address is bad, the program ends, and with it the handle. */
    copy_out(process, to, &handle, sizeof handle);
    return error_for_program(e);
}

long call_stream_close(Process *process, const long args[6])
{
    return error_for_program(handle_close(process, args[0], HANDLE_STREAM));
}

/* sender can be NULL. */
static Error read_stream(Process *process, long handle, const StreamReadFrom *r)
{
    void *stream;
    size_t got = 0;

    if (!process_memory_ok(process, r->to, r->size, true) ||
        (r->sender && !process_memory_ok(process, r->sender, r->sender_size, true)))
        return ERROR_STOPPED;
    Error e = handle_begin(process, handle, HANDLE_STREAM, &stream);
    if (e == OK) {
        e = stream_read_from(stream, r->to, r->size, &got, r->sender, r->sender_size, r->limit_ms);
        handle_end(process, handle);
    }
    if (r->got)
        copy_out(process, r->got, &got, sizeof got);
    return error_for_program(e);
}

long call_stream_read(Process *process, const long args[6])
{
    return read_stream(process, args[0],
                       &(StreamReadFrom){ .to = (void *)args[1], .size = (size_t)args[2],
                                          .got = (size_t *)args[3], .limit_ms = (uint32_t)args[4] });
}

long call_stream_read_from(Process *process, const long args[6])
{
    StreamReadFrom r;

    if (!copy_in(process, &r, (const void *)args[1], sizeof r))
        return 0;
    return read_stream(process, args[0], &r);
}

long call_stream_write(Process *process, const long args[6])
{
    const void *from = (const void *)args[1];
    size_t size = (size_t)args[2], *to = (size_t *)args[3], written = 0;
    char sender[SENDER_SIZE];
    void *stream;

    if (!process_memory_ok(process, from, size, false))
        return 0;
    Error e = handle_begin(process, args[0], HANDLE_STREAM, &stream);
    if (e == OK) {
        snprintf(sender, sizeof sender, "%d", process->number);
        e = stream_write_as(stream, sender, from, size, &written, (uint32_t)args[4]);
        handle_end(process, args[0]);
    }
    if (to)
        copy_out(process, to, &written, sizeof written);
    return error_for_program(e);
}

long call_stream_move(Process *process, const long args[6])
{
    /* In two halves, since a value of the gate has 32 bits on the board. */
    int64_t distance = (int64_t)((uint64_t)(uint32_t)args[2] << 32 | (uint32_t)args[1]);
    MoveFrom from = (MoveFrom)args[3];
    uint64_t *to = (uint64_t *)args[4], position;
    void *stream;

    if (from != FROM_START && from != FROM_HERE && from != FROM_END)
        return ERROR_BAD_REQUEST;
    Error e = handle_begin(process, args[0], HANDLE_STREAM, &stream);
    if (e == OK) {
        e = stream_move(stream, distance, from, &position);
        handle_end(process, args[0]);
    }
    if (e == OK && to)
        copy_out(process, to, &position, sizeof position);
    return error_for_program(e);
}
