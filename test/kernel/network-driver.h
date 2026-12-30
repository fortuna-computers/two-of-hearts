/* For the tests of net: a network that does what the test says. Its connections send back what they get.
 *
 * What an address does depends on its last byte: see `connect_fake`. The names it knows are in `names`. */
#ifndef NETWORK_DRIVER_H
#define NETWORK_DRIVER_H

#include "devices/network.h"
#include "test.h"

#define SLOTS 40      /* connections that it remembers, also after they were closed */
#define DRIVER_MOST 33 /* that may be open: one more than net allows */
#define ROOM 64       /* bytes that a connection holds */
#define SEARCHES 4    /* at once, as the Nano's */

/* The last byte of an address. */
enum { OPENS = 1, REFUSES, CANT, SILENT, OPENS_LATER };

struct NetworkConnection {
    bool open; /* the module hasn't closed it */
    bool connected, failed;
    void *owner;
    NetworkAddress to;
    char bytes[ROOM];
    size_t count;
    bool ended;      /* the other side: after `bytes` comes the end */
    bool wants_data, wants_room; /* an event is owed */
};

typedef struct {
    void *owner; /* NULL: free */
    char name[20];
} FakeSearch;

/* Covers all below. Held during the events, as in the emulator's driver. */
static Lock fake_lock;
static Device *fake_device;
static NetworkConnection fakes[SLOTS];
static int next_fake;
static NetworkConnection *last_fake; /* the last that connect gave */
static FakeSearch searches[SEARCHES];
static bool online = true;
static bool held_answered;
static bool events_first; /* the events of a connect or search come before the call returns */
static atomic_int fakes_open, searches_asked, searches_most, cancels;

/* ---- Connections. With the lock ---- */

static void fake_connect_now(NetworkConnection *c)
{
    c->connected = true;
    network_connected_event(fake_device, c->owner);
    network_data_event(fake_device, c->owner); /* a false alarm */
}

static void fake_fail(NetworkConnection *c, Error e)
{
    c->failed = true;
    network_failed_event(fake_device, c->owner, e);
}

static NetworkConnection *new_fake(const NetworkAddress *to, void *owner)
{
    if (atomic_load(&fakes_open) == DRIVER_MOST)
        return NULL;
    while (fakes[next_fake].open)
        next_fake = (next_fake + 1) % SLOTS;
    NetworkConnection *c = &fakes[next_fake];
    next_fake = (next_fake + 1) % SLOTS; /* so that a slot is empty for long, and a late call to it is seen */
    *c = (NetworkConnection){ .open = true, .owner = owner, .to = *to, .wants_data = true };
    atomic_fetch_add(&fakes_open, 1);
    return c;
}

/* What happens to a connection by itself comes from another thread, or here before the call returns. */
static void begin_connecting(NetworkConnection *c)
{
    int kind = c->to.v6 ? c->to.bytes[15] : c->to.bytes[3];

    if (kind == OPENS)
        fake_connect_now(c);
    else if (kind == REFUSES)
        fake_fail(c, ERROR_NETWORK_REFUSED);
}

static Error connect_fake(Device *d, const NetworkAddress *to, void *owner, NetworkConnection **out)
{
    Error e = OK;

    (void)d;
    lock(&fake_lock);
    CHECK(owner && to->port > 0);
    bool here = to->v6 ? to->bytes[0] == 0 : to->bytes[0] == 127;
    CHECK(online || here); /* net asks before */
    NetworkConnection *c = (to->v6 ? to->bytes[15] : to->bytes[3]) == CANT ? NULL
                                                                           : new_fake(to, owner);
    if (!c) {
        e = ERROR_NETWORK_UNREACHABLE;
    } else {
        *out = last_fake = c;
        if (events_first)
            begin_connecting(c);
    }
    unlock(&fake_lock);
    return e;
}

static Error send_fake(Device *d, NetworkConnection *c, const void *from, size_t size, size_t *sent)
{
    Error e = OK;

    (void)d;
    *sent = 0;
    lock(&fake_lock);
    CHECK(c->open && size > 0);
    size_t room = ROOM - c->count;
    if (c->failed) {
        e = ERROR_NETWORK_CONNECTION_LOST;
    } else if (!c->connected || room == 0) {
        c->wants_room = true;
        e = ERROR_NETWORK_TRY_LATER;
    } else {
        *sent = size < room ? size : room;
        memcpy(c->bytes + c->count, from, *sent);
        c->count += *sent;
        if (c->wants_data)
            network_data_event(d, c->owner);
        c->wants_data = false;
    }
    unlock(&fake_lock);
    return e;
}

static Error receive_fake(Device *d, NetworkConnection *c, void *to, size_t size, size_t *got)
{
    Error e = OK;

    (void)d;
    *got = 0;
    lock(&fake_lock);
    CHECK(c->open && size > 0);
    if (c->failed) {
        e = ERROR_NETWORK_CONNECTION_LOST;
    } else if (c->count == 0 && !c->ended) {
        c->wants_data = true;
        e = ERROR_NETWORK_TRY_LATER;
    } else {
        *got = size < c->count ? size : c->count;
        memcpy(to, c->bytes, *got);
        c->count -= *got;
        memmove(c->bytes, c->bytes + *got, c->count);
        if (c->wants_room && *got > 0) {
            c->wants_room = false;
            network_room_event(d, c->owner);
        }
    }
    unlock(&fake_lock);
    return e;
}

static Error close_fake(Device *d, NetworkConnection *c)
{
    (void)d;
    lock(&fake_lock);
    CHECK(c->open); /* once, and never one of before a restart */
    c->open = false;
    atomic_fetch_sub(&fakes_open, 1);
    unlock(&fake_lock);
    return OK;
}

static Error local_address_fake(Device *d, NetworkConnection *c, NetworkAddress *out)
{
    (void)d;
    lock(&fake_lock);
    CHECK(c->open);
    *out = (NetworkAddress){ .bytes = { 10, 0, 0, 100 }, .port = 5000 };
    unlock(&fake_lock);
    return OK;
}

static Error interfaces_fake(Device *d, NetworkInterface *list, unsigned size, unsigned *count)
{
    (void)d;
    CHECK(size >= 2);
    lock(&fake_lock);
    list[0] = (NetworkInterface){ .name = "ethernet" };
    list[1] = (NetworkInterface){ .name = "wifi", .connected = online };
    unlock(&fake_lock);
    *count = 2;
    return OK;
}

/* ---- Names ---- */

#define V4(last) { .bytes = { 10, 0, 0, last } }
#define V6(last) { .v6 = true, .bytes = { [0] = 0xfd, [15] = last } }

static const struct {
    const char *name;
    Error error;
    unsigned count;
    NetworkAddress list[3];
} names[] = {
    { "one", OK, 1, { V4(OPENS) } },
    { "two", OK, 2, { V4(REFUSES), V4(OPENS) } },
    { "mixed", OK, 3, { V6(OPENS), V4(REFUSES), V4(CANT) } },
    { "bad", OK, 3, { V6(REFUSES), V4(CANT), V4(REFUSES) } },
    { "none", OK, 0, { V4(0) } },
    { "missing", ERROR_NETWORK_NOT_FOUND, 0, { V4(0) } },
    { "slow", OK, 1, { V4(SILENT) } },
    { "held", OK, 1, { V4(OPENS) } }, /* answered only after answer_held */
};

/* With the lock. "silent" and others that it doesn't know get no answer. */
static void answer_search(FakeSearch *s)
{
    void *owner = s->owner;

    for (size_t i = 0; owner && i < sizeof names / sizeof names[0]; i++)
        if (strcmp(names[i].name, s->name) == 0 && (held_answered || strcmp(s->name, "held") != 0)) {
            s->owner = NULL;
            network_address_found_event(fake_device, owner, names[i].error, names[i].list,
                                        names[i].count);
            return;
        }
}

static Error find_address_fake(Device *d, const char *name, void *owner)
{
    int used = 0;
    FakeSearch *free = NULL;

    (void)d;
    lock(&fake_lock);
    for (int i = 0; i < SEARCHES; i++) {
        used += searches[i].owner != NULL;
        if (!searches[i].owner)
            free = &searches[i];
    }
    if (free) {
        free->owner = owner;
        snprintf(free->name, sizeof free->name, "%s", name);
        atomic_fetch_add(&searches_asked, 1);
        if (used + 1 > atomic_load(&searches_most))
            atomic_store(&searches_most, used + 1);
        if (events_first)
            answer_search(free);
    }
    unlock(&fake_lock);
    return free ? OK : ERROR_NO_MEMORY;
}

static Error cancel_fake(Device *d, void *owner)
{
    (void)d;
    lock(&fake_lock);
    for (int i = 0; i < SEARCHES; i++)
        if (searches[i].owner == owner) {
            searches[i].owner = NULL;
            atomic_fetch_add(&cancels, 1);
        }
    unlock(&fake_lock);
    return OK;
}

/* ---- The thread, for the events that come after the calls; and the driver ---- */

static atomic_bool fake_stopping, fake_running;

static void run_fake(void *arg)
{
    (void)arg;
    while (!atomic_load(&fake_stopping)) {
        lock(&fake_lock);
        for (int i = 0; i < SEARCHES; i++)
            answer_search(&searches[i]);
        for (int i = 0; i < SLOTS; i++)
            if (fakes[i].open && !fakes[i].connected && !fakes[i].failed)
                begin_connecting(&fakes[i]);
        unlock(&fake_lock);
        thread_sleep(1);
    }
    atomic_store(&fake_running, false);
}

static Error start_fake(void);

static void stop_fake(void)
{
    atomic_store(&fake_stopping, true);
    WAIT_SOON(!atomic_load(&fake_running));
    CHECK(!atomic_load(&fake_running));
    lock(&fake_lock);
    for (int i = 0; i < SLOTS; i++)
        fakes[i].open = false;
    memset(searches, 0, sizeof searches);
    atomic_store(&fakes_open, 0);
    fake_device = NULL;
    unlock(&fake_lock);
}

static NetworkDriver fake_driver = {
    .common = { .part = { .name = "fake" }, .type = "network", .start = start_fake, .stop = stop_fake },
    .find_address = find_address_fake,
    .cancel = cancel_fake,
    .connect = connect_fake,
    .send = send_fake,
    .receive = receive_fake,
    .close = close_fake,
    .local_address = local_address_fake,
    .interfaces = interfaces_fake,
};
static Driver *const fake_drivers[] = { &fake_driver.common, NULL };

static Error start_fake(void)
{
    Device *d = device_add(&fake_driver.common, "fake network", NULL);

    if (!d)
        return ERROR_NO_MEMORY;
    lock(&fake_lock);
    fake_device = d;
    unlock(&fake_lock);
    atomic_store(&fake_stopping, false);
    atomic_store(&fake_running, true);
    return thread_create("fake", run_fake, NULL, 4096, PRIORITY_NORMAL) ? OK : ERROR_NO_MEMORY;
}

/* ---- What the test makes happen ---- */

static inline void set_online(bool on)
{
    lock(&fake_lock);
    online = on;
    unlock(&fake_lock);
}

static inline void set_events_first(bool first)
{
    lock(&fake_lock);
    events_first = first;
    unlock(&fake_lock);
}

static inline void answer_held(bool answer)
{
    lock(&fake_lock);
    held_answered = answer;
    unlock(&fake_lock);
}

/* The other side of the last connection sends this, and ends if so. */
static inline void arrive(const char *text, bool end)
{
    lock(&fake_lock);
    NetworkConnection *c = last_fake;
    size_t size = strlen(text);
    CHECK(c->open && size <= ROOM - c->count);
    memcpy(c->bytes + c->count, text, size);
    c->count += size;
    c->ended = end;
    if (c->wants_data)
        network_data_event(fake_device, c->owner);
    c->wants_data = false;
    unlock(&fake_lock);
}

static inline void let_open(void)
{
    lock(&fake_lock);
    fake_connect_now(last_fake);
    unlock(&fake_lock);
}

static inline void break_last(void)
{
    lock(&fake_lock);
    fake_fail(last_fake, ERROR_NETWORK_CONNECTION_LOST);
    unlock(&fake_lock);
}

#endif
