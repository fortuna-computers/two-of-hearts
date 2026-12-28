/* What the tests of both networks share: the events of each connection, and the loops of
 * doc/internals/drivers.md around the calls. */
#ifndef NETWORK_COMMON_H
#define NETWORK_COMMON_H

#include "devices/network.h"

#include "test.h"

#define NETWORK_WAIT_US 20000000u /* less than the 30 s that the board's tests get */

/* What came for one connection. Its address is the connection's owner. */
typedef struct {
    int connected, visitor, data, room, failed;
    int connected_before_data; /* data events that came before the connected one */
    Error error;               /* of the last failed_event */
    bool closed;               /* from here on, no event may come */
} Events;

static Lock events_lock; /* covers every Events */
static Thread *test_thread;
static Device *current;
static int removed;

#define NOTE(owner, statement)        \
    do {                              \
        Events *e = (owner);          \
        lock(&events_lock);           \
        CHECK(!e->closed);            \
        statement;                    \
        unlock(&events_lock);         \
        thread_wake(test_thread);     \
    } while (0)

static inline void added_event(Device *d)
{
    current = d;
}

static inline void removed_event(Device *d, bool restarting)
{
    (void)restarting;
    CHECK(d == current);
    current = NULL;
    removed++;
}

static inline void connected_event(Device *d, void *owner)
{
    (void)d;
    NOTE(owner, (e->connected++, e->connected_before_data = e->data));
}

static inline void visitor_event(Device *d, void *owner)
{
    (void)d;
    NOTE(owner, e->visitor++);
}

static inline void data_event(Device *d, void *owner)
{
    (void)d;
    NOTE(owner, e->data++);
}

static inline void room_event(Device *d, void *owner)
{
    (void)d;
    NOTE(owner, e->room++);
}

static inline void failed_event(Device *d, void *owner, Error error)
{
    (void)d;
    NOTE(owner, (e->failed++, e->error = error));
}

static NetworkEvents events = {
    .common = { DEVICE_NETWORK, added_event, removed_event },
    .connected_event = connected_event,
    .visitor_event = visitor_event,
    .data_event = data_event,
    .room_event = room_event,
    .failed_event = failed_event,
};

static inline int count(const int *counter)
{
    lock(&events_lock);
    int value = *counter;
    unlock(&events_lock);
    return value;
}

/* Waits until the counter has passed `seen`. False, and a failed check, if it never does. */
static inline bool wait_past(const int *counter, int seen)
{
    uint64_t end_us = time_now_us() + NETWORK_WAIT_US;

    while (count(counter) <= seen) {
        if (time_now_us() >= end_us) {
            CHECK(!"the event came");
            return false;
        }
        thread_sleep(10);
    }
    return true;
}

static inline NetworkAddress local(uint16_t port)
{
    return (NetworkAddress){ .bytes = { 127, 0, 0, 1 }, .port = port };
}

static inline uint16_t port_of(NetworkConnection *c)
{
    NetworkAddress a;

    CHECK(network_local_address(current, c, &a) == OK);
    return a.port;
}

static inline void close_it(NetworkConnection *c, Events *owner)
{
    CHECK(network_close(current, c) == OK);
    lock(&events_lock);
    owner->closed = true;
    unlock(&events_lock);
}

/* A server on a free port. */
static inline NetworkConnection *serve_any(Events *owner, uint16_t *port)
{
    NetworkConnection *server = NULL;

    CHECK(network_serve(current, 0, owner, &server) == OK);
    *port = port_of(server);
    return server;
}

static inline NetworkConnection *accept_one(NetworkConnection *server, Events *server_owner,
                                            Events *owner, NetworkAddress *from)
{
    NetworkConnection *c = NULL;
    Error e;

    for (;;) {
        int seen = count(&server_owner->visitor);

        e = network_accept(current, server, owner, &c, from);
        if (e != ERROR_NETWORK_TRY_LATER || !wait_past(&server_owner->visitor, seen))
            break;
    }
    CHECK(e == OK);
    return c;
}

/* Both ends of a new connection. */
static inline bool connect_pair(NetworkConnection *server, uint16_t port, Events *server_owner,
                                NetworkConnection **a, Events *a_owner, NetworkConnection **b,
                                Events *b_owner)
{
    NetworkAddress to = local(port), from;

    CHECK(network_connect(current, &to, a_owner, a) == OK);
    *b = accept_one(server, server_owner, b_owner, &from);
    return *b && wait_past(&a_owner->connected, 0);
}

/* Receives at least one byte, or the end (0). */
static inline Error receive_some(NetworkConnection *c, Events *owner, void *to, size_t size,
                                 size_t *got)
{
    for (;;) {
        int seen = count(&owner->data);
        Error e = network_receive(current, c, to, size, got);

        if (e != ERROR_NETWORK_TRY_LATER)
            return e;
        if (!wait_past(&owner->data, seen))
            return e;
    }
}

static inline uint8_t pattern(size_t i, unsigned seed)
{
    return (uint8_t)(i * 13 + i / 4096 + seed);
}

static inline Error receive_message(NetworkConnection *c, Events *owner, NetworkAddress *from,
                                    void *to, size_t size, size_t *got)
{
    for (;;) {
        int seen = count(&owner->data);
        Error e = network_receive_from(current, c, from, to, size, got);

        if (e != ERROR_NETWORK_TRY_LATER || !wait_past(&owner->data, seen))
            return e;
    }
}

/* Call it before drivers_start. */
static inline void network_test_begin(void)
{
    test_thread = thread_self();
    lock_init(&events_lock);
    events_register(&events.common);
}

#endif
