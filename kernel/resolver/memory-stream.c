/* A ring of bytes. A place in it is the count of all bytes put in before, since the creation, so a
 * reader that fell behind is one whose place is before the oldest. */
#include "memory-stream.h"

#include <string.h>

#include "platform.h"
#include "platform_limits.h"
#include "resolver.h"

#define NOT_A_READER UINT64_MAX /* the position of who opened a pipe to write */

/* Before each message, in the ring; the sender comes next, without its zero, and then the text. */
typedef struct {
    uint32_t size, sender_size;
} Header;

typedef struct {
    Resource resource; /* the first, so that a pointer to it is one to the whole */
    MemoryStreamOptions options;
    Lock lock; /* covers all below */
    bool used;    /* open somewhere, or about to be */
    bool removed;
    bool gone;    /* its owner too: nobody reads or writes any more */
    unsigned readers, writers;     /* of a pipe */
    bool had_reader, had_writer;   /* since the creation */
    uint64_t oldest, end; /* what is kept is between the two */
    size_t size;
    char ring[];
} MemoryStream;

static MemoryStream *stream_of(Resource *resource)
{
    return (MemoryStream *)resource;
}

/* ---- The ring. With the lock ---- */

static size_t room(const MemoryStream *m)
{
    return m->size - (size_t)(m->end - m->oldest);
}

static void put(MemoryStream *m, const void *from, size_t size)
{
    size_t start = m->end % m->size, first = m->size - start;

    if (first > size)
        first = size;
    memcpy(m->ring + start, from, first);
    memcpy(m->ring, (const char *)from + first, size - first);
    m->end += size;
}

static void copy_out(const MemoryStream *m, uint64_t place, void *to, size_t size)
{
    size_t start = place % m->size, first = m->size - start;

    if (first > size)
        first = size;
    memcpy(to, m->ring + start, first);
    memcpy((char *)to + first, m->ring, size - first);
}

static Header header_at(const MemoryStream *m, uint64_t place)
{
    Header header;

    copy_out(m, place, &header, sizeof header);
    return header;
}

/* What the message takes in the ring. */
static size_t whole_size(Header header)
{
    return sizeof header + header.sender_size + header.size;
}

/* Throws away the oldest, messages whole. */
static void make_room(MemoryStream *m, size_t needed)
{
    if (m->options.message == 0 && room(m) < needed)
        m->oldest += needed - room(m);
    while (room(m) < needed)
        m->oldest += whole_size(header_at(m, m->oldest));
}

/* ---- Reading ---- */

/* The message at *place, which moves to the next one. */
static Error take_message(const MemoryStream *m, uint64_t *place, void *to, size_t size,
                          size_t *got, char *sender)
{
    Header header = header_at(m, *place);
    uint64_t start = *place + sizeof header;

    *got = header.size;
    if (header.size > size)
        return ERROR_STREAM_MESSAGE_TOO_LONG;
    if (sender) {
        copy_out(m, start, sender, header.sender_size);
        sender[header.sender_size] = '\0';
    }
    copy_out(m, start + header.sender_size, to, header.size);
    *place += whole_size(header);
    return OK;
}

static void take_bytes(const MemoryStream *m, uint64_t *place, void *to, size_t size, size_t *got)
{
    uint64_t left = m->end - *place;

    *got = left < size ? (size_t)left : size;
    copy_out(m, *place, to, *got);
    *place += *got;
}

/* With the lock. */
static Error read_now(MemoryStream *m, uint64_t *position, void *to, size_t size, size_t *got,
                      char *sender)
{
    uint64_t *place = m->options.everyone ? position : &m->oldest;
    Error e = OK;

    if (m->gone)
        return ERROR_GONE;
    if (*position == NOT_A_READER)
        return ERROR_BAD_REQUEST;
    if (*place < m->oldest) {
        *place = m->oldest;
        return ERROR_STREAM_LOST;
    }
    if (*place == m->end)
        return m->options.pipe && m->had_writer && m->writers == 0 ? ERROR_STREAM_END
                                                                   : ERROR_NOTHING_NOW;
    if (!to)
        return OK;
    if (m->options.message > 0)
        e = take_message(m, place, to, size, got, sender);
    else
        take_bytes(m, place, to, size, got);
    if (e == OK && !m->options.everyone)
        resolver_ready(&m->resource); /* there is more room */
    return e;
}

static Error read_memory(Resource *resource, uint64_t *position, void *to, size_t size,
                         size_t *got, char *sender)
{
    MemoryStream *m = stream_of(resource);

    lock(&m->lock);
    Error e = read_now(m, position, to, size, got, sender);
    unlock(&m->lock);
    return e;
}

bool memory_stream_has(Resource *resource, const void *message, size_t size)
{
    MemoryStream *m = stream_of(resource);
    char text[64];
    bool has = false;

    lock(&m->lock);
    for (uint64_t place = m->oldest; place < m->end && !has;) {
        Header header = header_at(m, place);

        if (header.size == size && size <= sizeof text) {
            copy_out(m, place + sizeof header + header.sender_size, text, size);
            has = memcmp(text, message, size) == 0;
        }
        place += whole_size(header);
    }
    unlock(&m->lock);
    return has;
}

bool memory_stream_is_empty(Resource *resource)
{
    MemoryStream *m = stream_of(resource);

    lock(&m->lock);
    bool empty = m->oldest == m->end;
    unlock(&m->lock);
    return empty;
}

/* ---- Writing. With the lock ---- */

static Error put_message(MemoryStream *m, const char *sender, const void *from, size_t size,
                         size_t *written)
{
    /* A question is about the largest message, from the longest sender. */
    size_t sender_size = from ? strlen(sender) : SENDER_SIZE - 1;
    size_t text_size = from ? size : m->options.message;

    if (text_size > m->options.message)
        return ERROR_BAD_REQUEST;
    Header header = { .size = (uint32_t)text_size, .sender_size = (uint32_t)sender_size };
    size_t needed = whole_size(header);
    if (!m->options.everyone && room(m) < needed)
        return ERROR_NOTHING_NOW;
    if (!from)
        return OK;
    make_room(m, needed);
    put(m, &header, sizeof header);
    put(m, sender, sender_size);
    put(m, from, size);
    *written = size;
    return OK;
}

static Error put_bytes(MemoryStream *m, const void *from, size_t size, size_t *written)
{
    if (m->options.everyone) {
        if (size > m->size)
            return ERROR_BAD_REQUEST;
        make_room(m, size); /* 0 in a question */
    } else if (room(m) == 0) {
        return ERROR_NOTHING_NOW;
    }
    if (!from)
        return OK;
    *written = size < room(m) ? size : room(m);
    put(m, from, *written);
    return OK;
}

static Error write_now(MemoryStream *m, const char *sender, const void *from, size_t size,
                       size_t *written)
{
    bool messages = m->options.message > 0;

    if (m->gone)
        return ERROR_GONE;
    if (from && size == 0 && !messages)
        return OK;
    if (m->options.pipe && m->had_reader && m->readers == 0)
        return ERROR_STREAM_NO_READER;
    Error e = messages ? put_message(m, sender, from, size, written)
                       : put_bytes(m, from, size, written);
    if (e == OK && from)
        resolver_ready(&m->resource);
    return e;
}

Error memory_stream_write(Resource *resource, const char *sender, const void *from, size_t size,
                          size_t *written)
{
    MemoryStream *m = stream_of(resource);
    bool keep = true;

    if (strlen(sender) >= SENDER_SIZE)
        return ERROR_BAD_REQUEST;
    if (m->options.check && from) {
        Error e = m->options.check(m->options.owner, from, size, &keep);
        if (e != OK || !keep) {
            *written = e == OK ? size : 0;
            return e;
        }
    }
    lock(&m->lock);
    Error e = write_now(m, sender, from, size, written);
    unlock(&m->lock);
    if (e == OK && from && m->options.arrived)
        m->options.arrived(m->options.owner, from, size);
    return e;
}

static Error write_memory(Resource *resource, const void *from, size_t size, size_t *written)
{
    return memory_stream_write(resource, "", from, size, written);
}

/* ---- Who has it open ---- */

bool is_memory_stream(const Resource *resource)
{
    return resource->read == read_memory;
}

void memory_stream_join(Resource *resource, unsigned how, uint64_t *position)
{
    MemoryStream *m = stream_of(resource);

    lock(&m->lock);
    *position = m->options.keep ? m->oldest : m->end;
    if (m->options.pipe && how & OPEN_WRITE) {
        *position = NOT_A_READER;
        m->writers++;
        m->had_writer = true;
    } else if (m->options.pipe) {
        m->readers++;
        m->had_reader = true;
    }
    unlock(&m->lock);
}

void memory_stream_leave(Resource *resource, unsigned how)
{
    MemoryStream *m = stream_of(resource);

    lock(&m->lock);
    if (m->options.pipe) {
        if (how & OPEN_WRITE)
            m->writers--;
        else
            m->readers--;
        resolver_ready(resource); /* the other side may be waiting for one that won't come */
    }
    unlock(&m->lock);
}

/* ---- From its creation to its end ---- */

static void close_memory(Resource *resource)
{
    MemoryStream *m = stream_of(resource);

    lock(&m->lock);
    m->used = false;
    m->readers = m->writers = 0; /* those whose device went away didn't leave */
    bool removed = m->removed;
    unlock(&m->lock);
    if (removed)
        mem_free(m);
}

static size_t queue_size(const MemoryStreamOptions *options)
{
    return options->queue > 0 ? options->queue : STREAM_QUEUE_SIZE;
}

Error memory_stream_check(const MemoryStreamOptions *o)
{
    size_t queue = queue_size(o);

    return !(o->everyone && o->pipe) && !(o->keep && !o->everyone) &&
                   !((o->check || o->arrived) && o->message == 0) &&
                   queue <= MEMORY_STREAM_MAX && o->message <= queue ? OK : ERROR_BAD_REQUEST;
}

Error memory_stream_create(const MemoryStreamOptions *options, Resource **resource)
{
    /* So that the largest message fits, whoever sends it. */
    size_t size = queue_size(options) + (options->message > 0 ? sizeof(Header) + SENDER_SIZE : 0);

    Error e = memory_stream_check(options);

    *resource = NULL;
    if (e != OK)
        return e;
    if (mem_free_size() < MEMORY_KEPT_FREE + sizeof(MemoryStream) + size)
        return ERROR_NO_MEMORY;
    MemoryStream *m = mem_alloc(sizeof *m + size);
    if (!m)
        return ERROR_NO_MEMORY;
    *m = (MemoryStream){
        .resource = { .type = RESOURCE_STREAM, .read = read_memory, .write = write_memory,
                      .close = close_memory },
        .options = *options,
        .size = size,
    };
    lock_init(&m->lock);
    *resource = &m->resource;
    return OK;
}

void memory_stream_use(Resource *resource)
{
    MemoryStream *m = stream_of(resource);

    lock(&m->lock);
    m->used = true;
    unlock(&m->lock);
}

static void remove_stream(MemoryStream *m, bool gone)
{
    lock(&m->lock);
    m->removed = true;
    m->gone = gone;
    if (gone)
        resolver_ready(&m->resource);
    bool used = m->used;
    unlock(&m->lock);
    if (!used)
        mem_free(m);
}

void memory_stream_remove(Resource *resource)
{
    remove_stream(stream_of(resource), false);
}

void memory_stream_end(Resource *resource)
{
    MemoryStream *m = stream_of(resource);

    remove_stream(m, !m->options.pipe);
}
