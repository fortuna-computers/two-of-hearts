/* The calls for streams. What is read and written goes straight between the program's memory and the
 * module, without a copy: it is only data, so it doesn't matter if another thread changes it. */
#include "stream.h"

#include <stdio.h>

#include "calls.h"
#include "given.h"
#include "handles.h"
#include "program-memory.h"

Error process_stream_open(Process *process, const char *path, unsigned how, uint32_t limit_ms,
                          long *handle)
{
    Stream *stream;
    Error e = stream_open(path, how, &stream, limit_ms);

    *handle = 0;
    if (e == OK && (e = handle_add(process, HANDLE_STREAM, stream, path, handle)) != OK)
        stream_close(stream);
    return error_for_program(e);
}

long call_stream_open(ProcessThread *thread, const long args[6])
{
    long *to = (long *)args[2], handle = 0;
    Error e;
    char *path = copy_path_in(thread, (const char *)args[0], &e);

    if (path)
        e = process_stream_open(thread->process, path, (unsigned)args[1], (uint32_t)args[3], &handle);
    if (path && e == ERROR_WRONG_TYPE)
        e = given_open(thread->process, path, (unsigned)args[1], HANDLE_STREAM, &handle);
    mem_free(path);
    /* If the address is bad, the program ends, and with it the handle. */
    copy_out(thread, to, &handle, sizeof handle);
    return error_for_program(e);
}

long call_stream_close(ProcessThread *thread, const long args[6])
{
    return process_close(thread->process, args[0], HANDLE_STREAM);
}

Error process_stream_read(Process *process, long handle, const StreamReadFrom *r, size_t *got)
{
    void *stream;
    Error e = handle_begin(process, handle, HANDLE_STREAM, &stream);

    *got = 0;
    if (e == OK) {
        e = stream_read_from(stream, r->to, r->size, got, r->sender, r->sender_size, r->limit_ms);
        handle_end(process, handle);
    }
    return error_for_program(e);
}

/* sender can be NULL. */
static Error read_stream(ProcessThread *thread, long handle, const StreamReadFrom *r)
{
    size_t got;

    if (!process_memory_ok(thread, r->to, r->size, true) ||
        (r->sender && !process_memory_ok(thread, r->sender, r->sender_size, true)))
        return ERROR_STOPPED;
    Error e = process_stream_read(thread->process, handle, r, &got);
    if (r->got)
        copy_out(thread, r->got, &got, sizeof got);
    return e;
}

long call_stream_read(ProcessThread *thread, const long args[6])
{
    return read_stream(thread, args[0],
                       &(StreamReadFrom){ .to = (void *)args[1], .size = (size_t)args[2],
                                          .got = (size_t *)args[3], .limit_ms = (uint32_t)args[4] });
}

long call_stream_read_from(ProcessThread *thread, const long args[6])
{
    StreamReadFrom r;

    if (!copy_in(thread, &r, (const void *)args[1], sizeof r))
        return 0;
    return read_stream(thread, args[0], &r);
}

Error process_stream_write(Process *process, long handle, const void *from, size_t size,
                           size_t *written, uint32_t limit_ms)
{
    char sender[SENDER_SIZE];
    void *stream;
    Error e = handle_begin(process, handle, HANDLE_STREAM, &stream);

    *written = 0;
    if (e == OK) {
        snprintf(sender, sizeof sender, "%d", process->number);
        e = stream_write_as(stream, sender, from, size, written, limit_ms);
        handle_end(process, handle);
    }
    return error_for_program(e);
}

long call_stream_write(ProcessThread *thread, const long args[6])
{
    const void *from = (const void *)args[1];
    size_t size = (size_t)args[2], *to = (size_t *)args[3], written;

    if (!process_memory_ok(thread, from, size, false))
        return 0;
    Error e = process_stream_write(thread->process, args[0], from, size, &written, (uint32_t)args[4]);
    if (to)
        copy_out(thread, to, &written, sizeof written);
    else if (e == OK && written < size) /* interrupted, and the program wouldn't know that a part is missing */
        e = ERROR_INTERRUPTED;
    return e;
}

Error process_stream_move(Process *process, long handle, int64_t distance, MoveFrom from,
                          uint64_t *position)
{
    void *stream;

    if (from != FROM_START && from != FROM_HERE && from != FROM_END)
        return ERROR_BAD_REQUEST;
    Error e = handle_begin(process, handle, HANDLE_STREAM, &stream);
    if (e == OK) {
        e = stream_move(stream, distance, from, position);
        handle_end(process, handle);
    }
    return error_for_program(e);
}

long call_stream_move(ProcessThread *thread, const long args[6])
{
    /* In two halves, since a value of the gate has 32 bits on the board. */
    int64_t distance = (int64_t)((uint64_t)(uint32_t)args[2] << 32 | (uint32_t)args[1]);
    uint64_t *to = (uint64_t *)args[4], position;
    Error e = process_stream_move(thread->process, args[0], distance, (MoveFrom)args[3], &position);

    if (e == OK && to)
        copy_out(thread, to, &position, sizeof position);
    return e;
}
