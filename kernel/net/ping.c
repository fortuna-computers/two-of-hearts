#include "net/ping.h"

#include <stdio.h>
#include <string.h>

#include "net/internal.h"
#include "net/search.h"
#include "resolver.h"

#define PINGS 8 /* of one stream, without an answer or not read yet */
#define DATA_MOST 1472 /* bytes of data: with the headers, what fits in one Ethernet frame */
#define TIME_TEXT 12 /* "4294967.3" */

typedef struct {
    void *owner;      /* its number for the driver */
    uint64_t arrival; /* the order of the answers, from 1; 0: none yet */
    Error error;      /* instead of an answer */
    uint32_t us;
} Ping;

typedef struct PingStream PingStream;
struct PingStream {
    Resource resource; /* first */
    PingStream *next;
    /* net_lock covers the rest. */
    Error result; /* of the lookup of the name. ERROR_NOTHING_NOW: not yet */
    NetworkAddress to;
    Ping pings[PINGS]; /* in the order in which they were sent */
    unsigned count;
    uint64_t arrivals;
};

static PingStream *streams; /* all that are open. net_lock covers it */

/* ---- The pings of a stream. With net_lock ---- */

static Ping *find_ping(PingStream *s, const void *owner)
{
    for (unsigned i = 0; i < s->count; i++)
        if (s->pings[i].owner == owner)
            return &s->pings[i];
    return NULL;
}

static void take_out(PingStream *s, Ping *p)
{
    size_t after = (size_t)(&s->pings[s->count] - (p + 1));

    memmove(p, p + 1, after * sizeof *p);
    s->count--;
}

static void note_answer(PingStream *s, Ping *p, Error e, uint32_t us)
{
    p->arrival = ++s->arrivals;
    p->error = e;
    p->us = us;
    resolver_ready(&s->resource);
}

/* The one whose answer came first, or NULL. */
static Ping *first_answered(PingStream *s)
{
    Ping *first = NULL;

    for (unsigned i = 0; i < s->count; i++)
        if (s->pings[i].arrival && (!first || s->pings[i].arrival < first->arrival))
            first = &s->pings[i];
    return first;
}

/* ---- The driver's side ---- */

void ping_answered(const void *driver_owner, Error e, uint32_t us)
{
    lock(&net_lock);
    for (PingStream *s = streams; s; s = s->next) {
        Ping *p = find_ping(s, driver_owner);

        if (p && !p->arrival)
            note_answer(s, p, e, us);
    }
    unlock(&net_lock);
}

void pings_lost(void)
{
    for (PingStream *s = streams; s; s = s->next)
        for (unsigned i = 0; i < s->count; i++)
            if (!s->pings[i].arrival)
                note_answer(s, &s->pings[i], ERROR_NETWORK_CONNECTION_LOST, 0);
}

static void address_found(void *owner, Error e, const SearchAnswer *found)
{
    PingStream *s = owner;

    s->result = e;
    if (e == OK) {
        s->to = found->list[0];
        s->to.port = 0;
    }
    resolver_ready(&s->resource);
}

/* ---- The stream ---- */

static Error ping_opened(Resource *resource)
{
    lock(&net_lock);
    Error e = ((PingStream *)resource)->result;
    unlock(&net_lock);
    return e;
}

/* In milliseconds with one decimal, rounded. */
static size_t time_to_text(uint32_t us, char text[TIME_TEXT])
{
    unsigned tenths = us / 100 + (us % 100 >= 50);

    return (size_t)snprintf(text, TIME_TEXT, "%u.%u", tenths / 10, tenths % 10);
}

/* With net_lock. What isn't given stays. */
static Error give_answer(PingStream *s, Ping *p, void *to, size_t size, size_t *got)
{
    char text[TIME_TEXT];
    Error e = p->error;

    if (e == OK) {
        *got = time_to_text(p->us, text);
        if (*got > size)
            return ERROR_STREAM_MESSAGE_TOO_LONG;
        memcpy(to, text, *got);
    }
    take_out(s, p);
    return e;
}

static Error read_ping(Resource *resource, uint64_t *position, void *to, size_t size, size_t *got,
                       char *sender)
{
    PingStream *s = (PingStream *)resource;
    Error e = ERROR_NOTHING_NOW;

    (void)position, (void)sender;
    *got = 0;
    lock(&net_lock);
    Ping *p = first_answered(s);
    if (p)
        e = to ? give_answer(s, p, to, size, got) : p->error;
    unlock(&net_lock);
    return e;
}

/* Adds one, and gives its owner. *old: the one that was given up for it, which the driver may still have, or NULL.
 * With net_lock. */
static void *add_ping(PingStream *s, void **old)
{
    *old = NULL;
    if (s->count == PINGS) {
        if (!s->pings[0].arrival)
            *old = s->pings[0].owner;
        take_out(s, &s->pings[0]);
    }
    s->pings[s->count] = (Ping){ .owner = net_new_owner() };
    return s->pings[s->count++].owner;
}

/* The driver didn't send it. An unreachable computer is told by the read, as when that is only learned later. */
static Error not_sent(PingStream *s, const void *owner, Error e)
{
    lock(&net_lock);
    Ping *p = find_ping(s, owner);
    if (p && e == ERROR_NETWORK_UNREACHABLE) {
        if (!p->arrival)
            note_answer(s, p, e, 0);
        e = OK;
    } else if (p) {
        take_out(s, p);
    }
    unlock(&net_lock);
    return e;
}

static Error write_ping(Resource *resource, const void *from, size_t size, size_t *written)
{
    PingStream *s = (PingStream *)resource;
    void *owner = NULL, *old = NULL;
    Device *d;

    *written = 0;
    if (!from)
        return OK; /* there is always room: the oldest one leaves */
    if (size > DATA_MOST)
        return ERROR_BAD_REQUEST;
    lock(&net_lock);
    Error e = net_begin_locked(&d);
    if (e == OK)
        owner = add_ping(s, &old);
    unlock(&net_lock);
    if (e != OK)
        return ERROR_NETWORK_NONE;
    if (old)
        network_cancel(d, old);
    e = network_ping(d, &s->to, (unsigned)size, owner); /* `to` doesn't change any more */
    net_end(d);
    if (e != OK)
        e = not_sent(s, owner, e);
    if (e == OK)
        *written = size;
    return e;
}

/* Nobody reads or writes any more. */
static void close_ping(Resource *resource)
{
    PingStream *s = (PingStream *)resource, **link = &streams;
    Device *d;

    search_cancel(s);
    lock(&net_lock);
    while (*link != s)
        link = &(*link)->next;
    *link = s->next;
    bool tell = s->count > 0 && net_begin_locked(&d) == OK;
    unlock(&net_lock);
    if (tell) {
        for (unsigned i = 0; i < s->count; i++)
            if (!s->pings[i].arrival)
                network_cancel(d, s->pings[i].owner);
        net_end(d);
    }
    mem_free(s);
}

Error ping_open(const char *text, Resource **resource)
{
    Destination to;

    if (!host_from_text(text, &to))
        return ERROR_FILE_BAD_NAME;
    Error e = net_check(&to);
    if (e != OK)
        return e;
    PingStream *s = mem_alloc(sizeof *s);
    if (!s)
        return ERROR_NO_MEMORY;
    *s = (PingStream){ .resource = { .type = RESOURCE_STREAM, .opened = ping_opened, .read = read_ping,
                                     .write = write_ping, .close = close_ping },
                       .to = to.address,
                       .result = to.host[0] ? ERROR_NOTHING_NOW : OK };
    lock(&net_lock);
    s->next = streams;
    streams = s;
    unlock(&net_lock);
    if (to.host[0])
        e = search_start(to.host, s, address_found);
    if (e != OK) {
        close_ping(&s->resource);
        return e;
    }
    *resource = &s->resource;
    return OK;
}
