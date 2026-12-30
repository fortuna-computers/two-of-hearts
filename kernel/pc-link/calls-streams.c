/* The PC's calls for streams and blocks. What each does: kernel/process/calls-kernel.h */
#include "link-calls.h"
#include "signatures.h"

static size_t size_to_read(int64_t wanted)
{
    return wanted < PC_DATA_MAX ? (size_t)wanted : PC_DATA_MAX;
}

/* ---- Streams ---- */

Error run_stream_open(const LinkCall *c)
{
    const LinkValue *a = c->arguments;
    long handle;
    Error e = process_stream_open(c->process, a[0].text, (unsigned)a[1].number, (uint32_t)a[2].number,
                                  &handle);

    c->results[0].number = handle;
    return e;
}

Error run_stream_close(const LinkCall *c)
{
    return process_close(c->process, link_call_handle(c), HANDLE_STREAM);
}

/* Fills in the data. sender can be NULL. */
static Error read_stream(const LinkCall *c, size_t *got, char *sender)
{
    const LinkValue *a = c->arguments;
    const StreamReadFrom r = { .to = c->data, .size = size_to_read(a[1].number), .sender = sender,
                               .sender_size = sender ? SENDER_SIZE : 0, .limit_ms = (uint32_t)a[2].number };
    Error e = process_stream_read(c->process, link_call_handle(c), &r, got);

    c->results[0].data.at = c->data;
    c->results[0].data.size = e == ERROR_STREAM_MESSAGE_TOO_LONG ? 0 : *got; /* there it is the length */
    return e;
}

Error run_stream_read(const LinkCall *c)
{
    size_t got;

    return read_stream(c, &got, NULL);
}

Error run_stream_read_from(const LinkCall *c)
{
    /* In the answer too, but behind all that values_write puts before it. */
    char *sender = (char *)c->data + PC_DATA_MAX + 8 + 4;
    size_t got;

    sender[0] = '\0';
    Error e = read_stream(c, &got, sender);
    c->results[1].number = (int64_t)got;
    c->results[2].text = sender;
    return e;
}

Error run_stream_write(const LinkCall *c)
{
    const LinkValue *a = c->arguments;
    size_t written;
    Error e = process_stream_write(c->process, link_call_handle(c), a[1].data.at, a[1].data.size, &written,
                                   (uint32_t)a[2].number);

    c->results[0].number = (int64_t)written;
    return e;
}

Error run_stream_move(const LinkCall *c)
{
    const LinkValue *a = c->arguments;
    uint64_t position = 0;
    Error e = process_stream_move(c->process, link_call_handle(c), a[1].number, (MoveFrom)a[2].number, &position);

    c->results[0].number = (int64_t)position;
    return e;
}

/* ---- Blocks ---- */

Error run_block_open(const LinkCall *c)
{
    long handle;
    Error e = process_block_open(c->process, c->arguments[0].text, (unsigned)c->arguments[1].number, &handle);

    c->results[0].number = handle;
    return e;
}

Error run_block_close(const LinkCall *c)
{
    return process_close(c->process, link_call_handle(c), HANDLE_BLOCK);
}

Error run_block_read(const LinkCall *c)
{
    const LinkValue *a = c->arguments;

    c->results[0].data.at = c->data;
    return process_block_read(c->process, link_call_handle(c), (uint64_t)a[1].number, c->data,
                              size_to_read(a[2].number), &c->results[0].data.size);
}

Error run_block_write(const LinkCall *c)
{
    const LinkValue *a = c->arguments;
    size_t written;
    Error e = process_block_write(c->process, link_call_handle(c), (uint64_t)a[1].number, a[2].data.at,
                                  a[2].data.size, &written);

    c->results[0].number = (int64_t)written;
    return e;
}

Error run_block_size(const LinkCall *c)
{
    uint64_t size;
    Error e = process_block_size(c->process, link_call_handle(c), &size);

    c->results[0].number = (int64_t)size;
    return e;
}

Error run_block_resize(const LinkCall *c)
{
    return process_block_resize(c->process, link_call_handle(c), (uint64_t)c->arguments[1].number);
}
