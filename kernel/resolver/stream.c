/* Streams, for the kernel and later programs: turns, time limits, and waiting for modules, which
 * never wait themselves. */
#include "stream.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "kernel.h"
#include "memory-stream.h"
#include "platform.h"
#include "resolver/bytes.h"
#include "resolver/db-open.h"
#include "resolver/open-wait.h"
#include "resolver/places.h"
#include "resolver/stream-share.h"
#include "resolver/subscriptions.h"
#include "resolver/waits.h"
#include "utilities/utf8.h"

#define CLOSE_MS 1 /* between two looks at the calls that stream_close waits for */

struct Stream {
    OpenResource *open;
    const Resource *resource; /* only to compare: its device may be gone */
    unsigned how;
    bool has_bytes; /* a file, or the text of a database: any position can be read, and it is always ready */
    Draft *draft;   /* of a database, a file's too; or NULL */
    Lock moving; /* with has_bytes: held while the position is used and moved */
    uint64_t position; /* with has_bytes: used with that lock; else with the reading turn */
    Database *database; /* of a subscription: what it is about; or NULL */
    atomic_uint calls; /* inside it now */
    atomic_bool closed;
};

void resolver_ready(Resource *resource)
{
    waits_wake(resource);
}

/* ---- Opening and closing ---- */

static Error check_type(ResourceType type)
{
    return type == RESOURCE_STREAM || type == RESOURCE_FILE || type == RESOURCE_DATABASE
               ? OK
               : ERROR_WRONG_TYPE;
}

static Error look_at(OpenResource *open, const Resource **resource, bool *has_bytes)
{
    Resource *found;
    Error e = resolver_begin(open, &found);

    if (e != OK)
        return e;
    *resource = found;
    *has_bytes = found->type != RESOURCE_STREAM;
    e = check_type(found->type);
    resolver_end(open);
    return e;
}

static Error join_memory_stream(OpenResource *open, unsigned how, uint64_t *position)
{
    Resource *resource;
    Error e = resolver_begin(open, &resource);

    if (e != OK)
        return e;
    if (is_memory_stream(resource))
        memory_stream_join(resource, how, position);
    resolver_end(open);
    return OK;
}

Error stream_open(const char *path, unsigned how, Stream **stream, uint32_t limit_ms)
{
    Stream *s = mem_alloc(sizeof *s);
    OpenResource *open;
    const Resource *resource;
    Draft *draft = NULL;
    bool has_bytes = false;
    uint64_t position = 0;

    *stream = NULL;
    if (!s)
        return ERROR_NO_MEMORY;
    Error e = bytes_find(path, how, &open);
    if (e != OK) {
        mem_free(s);
        return e;
    }
    e = look_at(open, &resource, &has_bytes);
    if (e == OK)
        e = open_wait(open, limit_ms);
    if (e == OK)
        e = join_memory_stream(open, how, &position);
    if (e == OK)
        e = bytes_open(open, how, &draft);
    if (e != OK) {
        resolver_close(open);
        mem_free(s);
        return e;
    }
    *s = (Stream){ .open = open, .resource = resource, .how = how, .has_bytes = has_bytes,
                   .draft = draft, .position = position };
    lock_init(&s->moving);
    *stream = s;
    return OK;
}

Error stream_create(OpenResource *open, const Resource *resource, Database *database, Stream **stream)
{
    Stream *s = mem_alloc(sizeof *s);

    if (!s)
        return ERROR_NO_MEMORY;
    database_hold(database);
    *s = (Stream){ .open = open, .resource = resource, .how = OPEN_READ, .database = database };
    lock_init(&s->moving);
    *stream = s;
    return OK;
}

/* If the device went away, nobody is left to be told. */
static void leave_memory_stream(Stream *s)
{
    Resource *resource;

    if (resolver_begin(s->open, &resource) != OK)
        return;
    if (is_memory_stream(resource))
        memory_stream_leave(resource, s->how);
    resolver_end(s->open);
}

static Error end_stream(Stream *s, bool save)
{
    Error e = OK;

    atomic_store(&s->closed, true);
    waits_wake(s->resource);
    while (atomic_load(&s->calls) > 0)
        thread_sleep(CLOSE_MS);
    leave_memory_stream(s);
    if (s->draft && save)
        e = draft_save(s->open, s->draft, &(int){ 0 });
    bytes_close(s->open, s->how, s->draft);
    resolver_close(s->open);
    if (s->database)
        database_release(s->database);
    mem_free(s);
    return e;
}

Error stream_close(Stream *s)
{
    return end_stream(s, true);
}

Error stream_abandon(Stream *s)
{
    return end_stream(s, false);
}

/* Around each call. After stream_leave the stream may be gone. */
static void stream_enter(Stream *s)
{
    atomic_fetch_add(&s->calls, 1);
}

static void stream_leave(Stream *s)
{
    atomic_fetch_sub(&s->calls, 1);
}

Error stream_info(Stream *s, Details *details)
{
    stream_enter(s);
    Error e = resource_info(s->open, s->draft, details);
    stream_leave(s);
    return e;
}

bool stream_may_write(const Stream *s)
{
    return s->how & OPEN_WRITE;
}

OpenResource *stream_resource(const Stream *s)
{
    return s->open;
}

static Error check_file(Stream *s)
{
    Resource *resource;
    Error e = resolver_begin(s->open, &resource);

    if (e != OK)
        return e;
    if (resource->type != RESOURCE_FILE)
        e = ERROR_WRONG_TYPE;
    else if (s->draft)
        e = ERROR_FILE_OPEN;
    resolver_end(s->open);
    return e;
}

Error stream_share_file(Stream *s, OpenResource **open, unsigned *how)
{
    Draft *draft; /* always NULL: while this stream may write, the file can't become a database */

    stream_enter(s);
    Error e = check_file(s);
    if (e == OK) {
        *open = s->open;
        *how = s->how & OPEN_WRITE; /* the rest was for the open, or for the position */
        places_hold(s->open);
        e = bytes_open(s->open, *how, &draft);
        if (e != OK)
            resolver_close(s->open);
    }
    stream_leave(s);
    return e;
}

/* resolver_begin, for one try. */
static Error begin_try(Stream *s, Resource **resource)
{
    return atomic_load(&s->closed) ? ERROR_GONE : resolver_begin(s->open, resource);
}

/* ---- Files, and the text of databases: always ready, so they have no limit ---- */

static Error read_bytes(Stream *s, void *to, size_t size, size_t *got)
{
    lock(&s->moving);
    Error e = bytes_read(s->open, s->draft, s->position, to, size, got);
    s->position += *got;
    unlock(&s->moving);
    return e == OK && *got == 0 && size > 0 ? ERROR_STREAM_END : e;
}

static Error write_bytes(Stream *s, const void *from, size_t size, size_t *written)
{
    if (!(s->how & OPEN_WRITE))
        return ERROR_FILE_READ_ONLY;
    lock(&s->moving);
    uint64_t position = s->how & OPEN_END ? AT_END : s->position;
    Error e = bytes_write(s->open, s->draft, &position, from, size, written);
    if (position != AT_END)
        s->position = position;
    unlock(&s->moving);
    return e;
}

/* False: before 0, or too far. AT_END is no position. */
static bool add_distance(uint64_t start, int64_t distance, uint64_t *position)
{
    uint64_t length = distance < 0 ? -(uint64_t)distance : (uint64_t)distance;

    if (distance < 0 ? length > start : length >= AT_END - start)
        return false;
    *position = distance < 0 ? start - length : start + length;
    return true;
}

Error stream_move(Stream *s, int64_t distance, MoveFrom from, uint64_t *position)
{
    uint64_t size;

    if (!s->has_bytes)
        return ERROR_NOT_SUPPORTED;
    stream_enter(s);
    lock(&s->moving);
    Error e = bytes_size(s->open, s->draft, &size); /* always, to learn that the device went away */
    if (e == OK) {
        uint64_t start = from == FROM_END ? size : from == FROM_HERE ? s->position : 0;

        if (!add_distance(start, distance, &s->position))
            e = ERROR_BAD_REQUEST;
        else if (position)
            *position = s->position;
    }
    unlock(&s->moving);
    stream_leave(s);
    return e;
}

Error stream_flush(Stream *s, int *bad_line)
{
    stream_enter(s);
    Error e = bytes_flush(s->open, s->draft, s->how & OPEN_WRITE, bad_line);
    stream_leave(s);
    return e;
}

/* ---- Reading ---- */

/* to NULL: only asks. ERROR_NOTHING_NOW also if another thread has the turn. */
static Error try_read(Stream *s, Waiter *waiter, int item, void *to, size_t size, size_t *got,
                      char *sender)
{
    bool *turn = &places_turns(s->open)->reading;
    Resource *resource;
    Error e = begin_try(s, &resource);

    if (e != OK)
        return e;
    if (!resource->read) {
        e = ERROR_NOT_SUPPORTED;
    } else if (!turn_take(turn, waiter, item)) {
        e = ERROR_NOTHING_NOW;
    } else {
        uint64_t position = s->position;

        *got = 0;
        if (sender)
            sender[0] = '\0';
        e = resource->read(resource, &position, to, size, got, sender);
        if (to)
            s->position = position;
        turn_end(turn);
    }
    resolver_end(s->open);
    return e;
}

static Error wait_and_read(Stream *s, void *to, size_t size, size_t *got, char *sender,
                           uint32_t limit_ms)
{
    WaitItem item = { .resource = s->resource };
    Waiter waiter;
    Error e;

    waits_begin(&waiter, &item, 1, limit_ms);
    do
        e = try_read(s, &waiter, 0, to, size, got, sender);
    while (e == ERROR_NOTHING_NOW && (e = waits_sleep(&waiter)) == OK);
    waits_end(&waiter);
    return e;
}

static Error read_stream(Stream *s, void *to, size_t size, size_t *got, char *sender,
                         uint32_t limit_ms)
{
    size_t count = 0;
    char nothing;
    Error e;

    if (got)
        *got = 0;
    if (!to && size > 0)
        return ERROR_BAD_REQUEST;
    if (!to)
        to = &nothing; /* NULL would be a question */
    stream_enter(s);
    if (s->has_bytes) {
        if (sender)
            sender[0] = '\0';
        e = read_bytes(s, to, size, &count);
    } else {
        e = wait_and_read(s, to, size, &count, sender, limit_ms);
    }
    stream_leave(s);
    if (got && (e == OK || e == ERROR_STREAM_MESSAGE_TOO_LONG))
        *got = count;
    return e;
}

Error stream_read(Stream *stream, void *to, size_t size, size_t *got, uint32_t limit_ms)
{
    return read_stream(stream, to, size, got, NULL, limit_ms);
}

Error stream_read_from(Stream *stream, void *to, size_t size, size_t *got, char *sender,
                       size_t sender_size, uint32_t limit_ms)
{
    if (sender && sender_size < SENDER_SIZE) {
        if (got)
            *got = 0;
        return ERROR_BAD_REQUEST;
    }
    return read_stream(stream, to, size, got, sender, limit_ms);
}

/* ---- Writing ---- */

/* What one stream_write has to do. */
typedef struct {
    const char *sender, *from;
    size_t size, done;
    bool has_turn; /* from its first byte to its last, also while it sleeps */
} Piece;

static Error check_write(const Stream *s, const Resource *resource)
{
    if (!(s->how & OPEN_WRITE))
        return ERROR_FILE_READ_ONLY;
    return resource->write ? OK : ERROR_NOT_SUPPORTED;
}

static Error call_write(Resource *resource, const char *sender, const void *from, size_t size,
                        size_t *written)
{
    if (is_memory_stream(resource))
        return memory_stream_write(resource, sender, from, size, written);
    return resource->write(resource, from, size, written);
}

/* One call to the module. */
static Error try_write(Stream *s, Waiter *waiter, Piece *p)
{
    size_t left = p->size - p->done, written = 0;
    Resource *resource;
    Error e = begin_try(s, &resource);

    if (e != OK)
        return e;
    e = check_write(s, resource);
    if (e == OK && !p->has_turn) {
        p->has_turn = turn_take(&places_turns(s->open)->writing, waiter, 0);
        e = p->has_turn ? OK : ERROR_NOTHING_NOW;
    }
    if (e == OK) {
        e = call_write(resource, p->sender, p->from + p->done, left, &written);
        if (written > left || (e == OK && written == 0 && left > 0))
            kernel_crash("stream_write: the module said %s, and took %zu bytes of %zu",
                         error_text(e), written, left);
        p->done += written;
    }
    resolver_end(s->open);
    return e;
}

static Error wait_and_write(Stream *s, const char *sender, const void *from, size_t size,
                            size_t *written, uint32_t limit_ms)
{
    Piece piece = { .sender = sender, .from = from, .size = size };
    WaitItem item = { .resource = s->resource };
    Waiter waiter;
    Error e;

    waits_begin(&waiter, &item, 1, limit_ms);
    for (;;) {
        e = try_write(s, &waiter, &piece);
        if (e == OK && piece.done == size)
            break;
        if (e == ERROR_NOTHING_NOW)
            e = waits_sleep(&waiter);
        else if (e == OK && waits_is_stopped())
            e = ERROR_STOPPED;
        else if (e == OK && waits_is_interrupted(&waiter))
            e = ERROR_INTERRUPTED;
        if (e != OK)
            break;
    }
    if (piece.has_turn)
        turn_end(&places_turns(s->open)->writing);
    waits_end(&waiter);
    *written = piece.done;
    return e;
}

Error stream_write_as(Stream *s, const char *sender, const void *from, size_t size,
                      size_t *written, uint32_t limit_ms)
{
    size_t count = 0;
    Error e = ERROR_BAD_REQUEST;

    if (from || size == 0) {
        if (!from)
            from = "";
        stream_enter(s);
        e = s->has_bytes ? write_bytes(s, from, size, &count)
                       : wait_and_write(s, sender, from, size, &count, limit_ms);
        stream_leave(s);
    }
    if (written)
        *written = count;
    /* Who can't see the count must not take a part for all. */
    return e == ERROR_INTERRUPTED && count > 0 && written ? OK : e;
}

Error stream_write(Stream *stream, const void *from, size_t size, size_t *written,
                   uint32_t limit_ms)
{
    return stream_write_as(stream, "", from, size, written, limit_ms);
}

/* ---- Waiting for several ---- */

static Error ask_room(Stream *s, Waiter *waiter, int item)
{
    bool *turn = &places_turns(s->open)->writing;
    Resource *resource;
    Error e = begin_try(s, &resource);

    if (e != OK)
        return e;
    e = check_write(s, resource);
    if (e == OK) {
        if (turn_take(turn, waiter, item)) {
            e = resource->write(resource, NULL, 0, &(size_t){ 0 });
            turn_end(turn);
        } else {
            e = ERROR_NOTHING_NOW;
        }
    }
    resolver_end(s->open);
    return e;
}

/* Marks those that are ready. ERROR_NOTHING_NOW if none is; ERROR_GONE if one was closed, since
 * nobody may use it again to learn that. */
static Error ask_all(StreamWait *waits, int count, Waiter *waiter)
{
    Error result = ERROR_NOTHING_NOW;

    for (int i = 0; i < count; i++) {
        Stream *s = waits[i].stream;
        Error e = s->has_bytes ? OK
                  : waits[i].wanted == WAIT_WRITE
                      ? ask_room(s, waiter, i)
                      : try_read(s, waiter, i, NULL, 0, &(size_t){ 0 }, NULL);

        waits[i].ready = e != ERROR_NOTHING_NOW;
        if (waits[i].ready)
            result = OK;
    }
    for (int i = 0; i < count; i++)
        if (atomic_load(&waits[i].stream->closed))
            result = ERROR_GONE;
    return result;
}

Error stream_wait(StreamWait *waits, int count, uint32_t limit_ms)
{
    WaitItem *items = NULL;
    Waiter waiter;
    Error e;

    if (count < 0)
        return ERROR_BAD_REQUEST;
    if (count > 0) {
        items = mem_alloc((size_t)count * sizeof *items);
        if (!items)
            return ERROR_NO_MEMORY;
    }
    for (int i = 0; i < count; i++) {
        stream_enter(waits[i].stream);
        items[i] = (WaitItem){ .resource = waits[i].stream->resource, .asks = true };
    }
    waits_begin(&waiter, items, count, limit_ms);
    do
        e = ask_all(waits, count, &waiter);
    while (e == ERROR_NOTHING_NOW && (e = waits_sleep(&waiter)) == OK);
    waits_end(&waiter);
    for (int i = 0; i < count; i++)
        stream_leave(waits[i].stream);
    mem_free(items);
    return e;
}

/* ---- The action read ---- */

/* As text in one line: what isn't, as \x1b. Ends with "..." if it doesn't fit. */
static void show_bytes(const char *bytes, size_t count, char *answer, size_t size)
{
    size_t used = 0, cut = 0; /* cut: the last place with room for the "..." */

    for (size_t i = 0; i < count;) {
        uint32_t character;
        size_t length = utf8_decode(bytes + i, count - i, &character);
        bool is_text = character != UTF8_INVALID && character >= 0x20 &&
                       !(character >= 0x7f && character < 0xa0);
        char shown[8];

        if (is_text) {
            memcpy(shown, bytes + i, length);
            shown[length] = '\0';
        } else {
            length = 1;
            snprintf(shown, sizeof shown, "\\x%02x", (unsigned)(unsigned char)bytes[i]);
        }
        if (used + sizeof "..." <= size)
            cut = used;
        if (used + strlen(shown) >= size) {
            snprintf(answer + cut, size - cut, "...");
            return;
        }
        strcpy(answer + used, shown);
        used += strlen(shown);
        i += length;
    }
}

Error stream_read_action(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    char bytes[256];
    size_t got;
    Stream *stream;
    Error e = stream_open(arguments[0].text, OPEN_READ, &stream, 0);

    (void)part;
    if (e != OK)
        return e;
    e = stream_read(stream, bytes, size < sizeof bytes ? size : sizeof bytes, &got, 0);
    stream_close(stream);
    if (e == ERROR_STREAM_MESSAGE_TOO_LONG)
        snprintf(answer, size, "it has %zu bytes", got);
    if (e == OK && got == 0)
        snprintf(answer, size, "an empty message");
    else if (e == OK)
        show_bytes(bytes, got, answer, size);
    if (e != ERROR_TIME_LIMIT)
        return e;
    snprintf(answer, size, "nothing now");
    return OK;
}
