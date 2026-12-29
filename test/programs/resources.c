/* Linked into every program. */
#include "resources.h"

Error stream_open(const char *path, unsigned how, Stream **stream, uint32_t limit_ms)
{
    return (Error)kernel_call(CALL_STREAM_OPEN, (long)path, (long)how, (long)stream, (long)limit_ms,
                              0, 0);
}

Error stream_close(Stream *stream)
{
    return (Error)kernel_call(CALL_STREAM_CLOSE, (long)stream, 0, 0, 0, 0, 0);
}

Error stream_read(Stream *stream, void *to, size_t size, size_t *got, uint32_t limit_ms)
{
    return (Error)kernel_call(CALL_STREAM_READ, (long)stream, (long)to, (long)size, (long)got,
                              (long)limit_ms, 0);
}

Error stream_read_from(Stream *stream, void *to, size_t size, size_t *got, char *sender,
                       size_t sender_size, uint32_t limit_ms)
{
    const StreamReadFrom r = { .size = size, .to = to, .got = got, .sender = sender,
                               .sender_size = sender_size, .limit_ms = limit_ms };

    return (Error)kernel_call(CALL_STREAM_READ_FROM, (long)stream, (long)&r, 0, 0, 0, 0);
}

Error stream_write(Stream *stream, const void *from, size_t size, size_t *written, uint32_t limit_ms)
{
    return (Error)kernel_call(CALL_STREAM_WRITE, (long)stream, (long)from, (long)size, (long)written,
                              (long)limit_ms, 0);
}

Error stream_move(Stream *stream, int64_t distance, MoveFrom from, uint64_t *position)
{
    return (Error)kernel_call(CALL_STREAM_MOVE, (long)stream, (long)(uint32_t)distance,
                              (long)(uint32_t)((uint64_t)distance >> 32), (long)from, (long)position, 0);
}

Error get_inherited_stream(const char *label, Stream **stream)
{
    return (Error)kernel_call(CALL_GET_INHERITED, HANDLE_STREAM, (long)label, (long)stream, 0, 0, 0);
}

Error get_inherited_block(const char *label, Block **block)
{
    return (Error)kernel_call(CALL_GET_INHERITED, HANDLE_BLOCK, (long)label, (long)block, 0, 0, 0);
}

Error get_inherited_database(const char *label, Database **db)
{
    return (Error)kernel_call(CALL_GET_INHERITED, HANDLE_DATABASE, (long)label, (long)db, 0, 0, 0);
}
