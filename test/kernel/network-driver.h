/* For the tests of net: a network that does what the test says. Its connections send back what they get, those
 * of visitors too.
 *
 * What an address does depends on its last byte: see `connect_fake`. The names it knows are in `names`. */
#ifndef NETWORK_DRIVER_H
#define NETWORK_DRIVER_H

#include "devices/network.h"
#include "test.h"

#define SLOTS 40      /* connections that it remembers, also after they were closed */
#define DRIVER_MOST 33 /* that may be open: one more than net allows */
#define ROOM 64       /* bytes that a connection holds */
#define PORTS 4       /* servers */
#define SEARCHES 4    /* at once, as the Nano's */
#define MESSAGES 4    /* that a UDP port holds */
#define FAKE_PINGS 32 /* that it remembers since forget_pings */

/* The last byte of an address. */
enum { OPENS = 1, REFUSES, CANT, SILENT, OPENS_LATER };

typedef struct {
    NetworkAddress from;
    size_t size;
    char *bytes;
} FakeMessage;

struct NetworkConnection {
    bool open; /* the module hasn't closed it */
    bool connected, failed;
    void *owner;
    NetworkAddress to;
    NetworkAddress here;         /* the `from` or `at` it was opened with; zeros without one */
    char bytes[ROOM];
    size_t count;
    bool ended;      /* the other side: after `bytes` comes the end */
    bool wants_data, wants_room; /* an event is owed */
    uint16_t port;               /* of a server */
    unsigned visitors;           /* that wait to be accepted. Each comes from 10.0.0.5, from the next port */
    bool keepalive, no_delay, ended_sending;

    /* UDP */
    bool udp;
    FakeMessage messages[MESSAGES]; /* to be received; `count` of them */
    NetworkAddress sent_to;         /* the last message that was sent */
    size_t sent_size;
    uint8_t sent_start[48];         /* its first bytes */
    unsigned sent;                  /* how many */
};

typedef struct {
    void *owner; /* NULL: free */
    char name[20]; /* or an address, whose name is looked for */
    bool by_address;
} FakeSearch;

typedef struct {
    void *owner; /* NULL: it is over */
    unsigned size;
    NetworkAddress to;
} FakePing;

/* Covers all below. Held during the events, as in the emulator's driver. */
static Lock fake_lock;
static Device *fake_device;
static NetworkConnection fakes[SLOTS];
static int next_fake;
static NetworkConnection *last_fake; /* the last that was opened or accepted */
static FakeSearch searches[SEARCHES];
static FakePing pings[FAKE_PINGS];
static int pings_sent;
static Error ping_error; /* what the next pings give */
static bool online = true;
static NetworkInterface fake_ethernet; /* what interfaces gives; name and automatic are filled in by the start */
static Error set_error;                /* what set_name and set_interface give */
static char told[200];                 /* the calls of these two, in order: "name=x ethernet=10.0.0.9/24 " */
static bool held_answered;
static bool udp_full; /* no message can be sent */
static bool events_first; /* the events of a connect or search come before the call returns */
static uint16_t next_visitor = 50000; /* its port */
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

/* What was opened at `here` leaves no place for another with the same port at `at`. */
static bool overlaps(const NetworkAddress *here, const NetworkAddress *at)
{
    static const uint8_t any_address[4];

    return memcmp(here->bytes, at->bytes, 4) == 0 || memcmp(here->bytes, any_address, 4) == 0 ||
           memcmp(at->bytes, any_address, 4) == 0;
}

/* 192.0.2.1, which is never this computer's. */
static bool is_foreign(const NetworkAddress *here)
{
    return !here->v6 && memcmp(here->bytes, (uint8_t[]){ 192, 0, 2, 1 }, 4) == 0;
}

static Error connect_fake(Device *d, const NetworkAddress *from, const NetworkAddress *to, void *owner,
                          NetworkConnection **out)
{
    Error e = OK;

    (void)d;
    if (from && is_foreign(from))
        return ERROR_BAD_REQUEST;
    if (from && from->port == 99) /* as in serve_fake */
        return ERROR_NETWORK_PORT_IN_USE;
    lock(&fake_lock);
    CHECK(owner && to->port > 0);
    bool here = to->v6 ? to->bytes[0] == 0 : to->bytes[0] == 127;
    CHECK(online || here); /* net asks before */
    NetworkConnection *c = (to->v6 ? to->bytes[15] : to->bytes[3]) == CANT ? NULL
                                                                           : new_fake(to, owner);
    if (!c) {
        e = ERROR_NETWORK_UNREACHABLE;
    } else {
        if (from)
            c->here = *from;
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
    CHECK(c->open && size > 0 && !c->ended_sending);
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

/* With the lock. */
static void forget_messages(NetworkConnection *c)
{
    for (size_t i = 0; c->udp && i < c->count; i++)
        mem_free(c->messages[i].bytes);
    c->count = 0;
}

static Error close_fake(Device *d, NetworkConnection *c)
{
    (void)d;
    lock(&fake_lock);
    CHECK(c->open); /* once, and never one of before a restart */
    c->open = false;
    forget_messages(c);
    atomic_fetch_sub(&fakes_open, 1);
    unlock(&fake_lock);
    return OK;
}

static Error local_address_fake(Device *d, NetworkConnection *c, NetworkAddress *out)
{
    (void)d;
    lock(&fake_lock);
    CHECK(c->open);
    *out = (NetworkAddress){ .bytes = { 10, 0, 0, 100 }, .port = c->port ? c->port : 5000 };
    unlock(&fake_lock);
    return OK;
}

/* ---- Servers, and options ---- */

/* A port is refused if a server at an address that overlaps has it. 99 is taken by somebody else. */
static Error serve_fake(Device *d, const NetworkAddress *at, void *owner, NetworkConnection **out)
{
    const uint16_t port = at->port;
    static uint16_t last_free = 40000;
    Error e = port == 99 ? ERROR_NETWORK_PORT_IN_USE : OK;

    (void)d;
    if (is_foreign(at))
        return ERROR_BAD_REQUEST;
    lock(&fake_lock);
    CHECK(owner);
    for (int i = 0; i < SLOTS; i++)
        if (fakes[i].open && port && fakes[i].port == port && !fakes[i].udp && !fakes[i].connected &&
            overlaps(&fakes[i].here, at))
            e = ERROR_NETWORK_PORT_IN_USE;
    NetworkConnection *c = e == OK ? new_fake(&(NetworkAddress){ 0 }, owner) : NULL;
    if (c) {
        c->here = *at;
        c->port = port ? port : ++last_free;
        c->failed = true; /* it neither connects nor sends */
        *out = last_fake = c;
    } else if (e == OK) {
        e = ERROR_NO_MEMORY;
    }
    unlock(&fake_lock);
    return e;
}

static Error accept_fake(Device *d, NetworkConnection *server, void *owner, NetworkConnection **out,
                         NetworkAddress *from)
{
    Error e = OK;

    (void)d;
    lock(&fake_lock);
    CHECK(server->open && server->port && owner);
    if (server->visitors == 0) {
        server->wants_data = true;
        e = ERROR_NETWORK_TRY_LATER;
    } else {
        *from = (NetworkAddress){ .bytes = { 10, 0, 0, 5 }, .port = next_visitor };
        NetworkConnection *c = new_fake(from, owner);
        if (c) {
            next_visitor++;
            server->visitors--;
            c->connected = true;
            c->port = server->port;
            if (events_first)
                network_data_event(d, owner);
            *out = last_fake = c;
        } else {
            e = ERROR_NO_MEMORY;
        }
    }
    unlock(&fake_lock);
    return e;
}

static Error end_sending_fake(Device *d, NetworkConnection *c)
{
    (void)d;
    lock(&fake_lock);
    CHECK(c->open && c->connected && !c->ended_sending);
    c->ended_sending = c->ended = true; /* the other side then ends too */
    if (c->wants_data)
        network_data_event(d, c->owner);
    unlock(&fake_lock);
    return OK;
}

static Error set_option_fake(Device *d, NetworkConnection *c, NetworkOption option, int value)
{
    (void)d;
    lock(&fake_lock);
    CHECK(c->open && c->connected);
    *(option == NETWORK_KEEPALIVE ? &c->keepalive : &c->no_delay) = value;
    unlock(&fake_lock);
    return OK;
}

static Error interfaces_fake(Device *d, NetworkInterface *list, unsigned size, unsigned *count)
{
    (void)d;
    CHECK(size >= 2);
    lock(&fake_lock);
    list[0] = fake_ethernet;
    list[1] = (NetworkInterface){ .name = "wifi", .connected = online };
    unlock(&fake_lock);
    *count = 2;
    return OK;
}

/* With the lock. */
static void note_told(const char *what, const char *value)
{
    size_t used = strlen(told);

    snprintf(told + used, sizeof told - used, "%s=%s ", what, value);
}

static Error set_interface_fake(Device *d, const NetworkInterface *interface)
{
    char text[32] = "automatic";

    lock(&fake_lock);
    Error e = set_error;
    if (!interface->automatic)
        snprintf(text, sizeof text, "%u.%u.%u.%u/%u", interface->address.bytes[0], interface->address.bytes[1],
                 interface->address.bytes[2], interface->address.bytes[3], interface->prefix);
    note_told(interface->name, text);
    if (e == OK && strcmp(interface->name, "ethernet") == 0) {
        bool connected = fake_ethernet.connected;
        fake_ethernet = *interface;
        fake_ethernet.connected = connected;
        network_interfaces_changed_event(d);
    }
    unlock(&fake_lock);
    return e;
}

static Error set_name_fake(Device *d, const char *name)
{
    (void)d;
    lock(&fake_lock);
    Error e = set_error;
    note_told("name", name);
    unlock(&fake_lock);
    return e;
}

/* ---- UDP ---- */

static uint16_t last_free_port = 40000;

static bool udp_is_taken(const NetworkAddress *at)
{
    for (int i = 0; i < SLOTS; i++)
        if (fakes[i].open && at->port && fakes[i].port == at->port && fakes[i].udp && overlaps(&fakes[i].here, at))
            return true;
    return false;
}

static Error open_udp_fake(Device *d, const NetworkAddress *at, void *owner, NetworkConnection **out)
{
    const uint16_t port = at->port;
    Error e = OK;

    (void)d;
    if (is_foreign(at))
        return ERROR_BAD_REQUEST;
    lock(&fake_lock);
    CHECK(owner);
    NetworkConnection *c = NULL;
    if (udp_is_taken(at))
        e = ERROR_NETWORK_PORT_IN_USE;
    else if (!(c = new_fake(&(NetworkAddress){ 0 }, owner)))
        e = ERROR_NO_MEMORY;
    if (c) {
        c->here = *at;
        c->port = port ? port : ++last_free_port;
        c->udp = c->failed = true; /* it neither connects nor sends */
        if (events_first)
            network_data_event(fake_device, owner);
        *out = last_fake = c;
    }
    unlock(&fake_lock);
    return e;
}

/* With the lock. */
static void put_message(NetworkConnection *c, const NetworkAddress *from, const void *bytes, size_t size)
{
    CHECK(c->open && c->udp && c->count < MESSAGES);
    if (c->count == MESSAGES)
        return;
    FakeMessage *m = &c->messages[c->count++];
    *m = (FakeMessage){ .from = *from, .size = size, .bytes = mem_alloc(size + 1) };
    memcpy(m->bytes, bytes, size);
    if (c->wants_data)
        network_data_event(fake_device, c->owner);
    c->wants_data = false;
}

/* An address that OPENS sends the message back. */
static Error send_to_fake(Device *d, NetworkConnection *c, const NetworkAddress *to, const void *from, size_t size)
{
    Error e = OK;

    (void)d;
    lock(&fake_lock);
    CHECK(c->open && c->udp && to->port && size <= 65507);
    if (udp_full) {
        c->wants_room = true;
        e = ERROR_NETWORK_TRY_LATER;
    } else if (!to->v6 && to->bytes[3] == CANT) {
        e = ERROR_NETWORK_UNREACHABLE;
    } else {
        c->sent_to = *to;
        c->sent_size = size;
        memcpy(c->sent_start, from, size < sizeof c->sent_start ? size : sizeof c->sent_start);
        c->sent++;
        if (!to->v6 && to->bytes[3] == OPENS)
            put_message(c, to, from, size);
    }
    unlock(&fake_lock);
    return e;
}

static Error receive_from_fake(Device *d, NetworkConnection *c, NetworkAddress *from, void *to, size_t size,
                               size_t *got)
{
    Error e = OK;

    (void)d;
    *got = 0;
    lock(&fake_lock);
    CHECK(c->open && c->udp);
    if (c->count == 0) {
        c->wants_data = true;
        e = ERROR_NETWORK_TRY_LATER;
    } else {
        FakeMessage m = c->messages[0];
        *from = m.from;
        *got = m.size;
        memcpy(to, m.bytes, m.size < size ? m.size : size);
        mem_free(m.bytes);
        memmove(&c->messages[0], &c->messages[1], --c->count * sizeof m);
    }
    unlock(&fake_lock);
    return e;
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

/* Names of addresses. */
static const struct {
    const char *address;
    Error error;
    const char *name;
} addresses[] = {
    { "10.0.0.1", OK, "one.example.com" },
    { "10.0.0.2", ERROR_NETWORK_NOT_FOUND, NULL },
    { "10.0.0.3", OK, "no name\n" },
};

/* With the lock. "silent" and others that it doesn't know get no answer. */
static void answer_search(FakeSearch *s)
{
    void *owner = s->owner;

    for (size_t i = 0; owner && s->by_address && i < sizeof addresses / sizeof addresses[0]; i++)
        if (strcmp(addresses[i].address, s->name) == 0) {
            s->owner = NULL;
            network_name_found_event(fake_device, owner, addresses[i].error, addresses[i].name);
            return;
        }
    for (size_t i = 0; owner && !s->by_address && i < sizeof names / sizeof names[0]; i++)
        if (strcmp(names[i].name, s->name) == 0 && (held_answered || strcmp(s->name, "held") != 0)) {
            s->owner = NULL;
            network_address_found_event(fake_device, owner, names[i].error, names[i].list,
                                        names[i].count);
            return;
        }
}

static Error search_fake(const char *name, bool by_address, void *owner)
{
    int used = 0;
    FakeSearch *free = NULL;

    lock(&fake_lock);
    for (int i = 0; i < SEARCHES; i++) {
        used += searches[i].owner != NULL;
        if (!searches[i].owner)
            free = &searches[i];
    }
    if (free) {
        free->owner = owner;
        free->by_address = by_address;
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

static Error find_address_fake(Device *d, const char *name, void *owner)
{
    (void)d;
    return search_fake(name, false, owner);
}

static Error find_name_fake(Device *d, const NetworkAddress *address, void *owner)
{
    char text[20];

    (void)d;
    CHECK(!address->v6);
    snprintf(text, sizeof text, "%u.%u.%u.%u", address->bytes[0], address->bytes[1], address->bytes[2],
             address->bytes[3]);
    return search_fake(text, true, owner);
}

/* ---- Pings: answered by the test, or at once with events_first ---- */

static Error ping_fake(Device *d, const NetworkAddress *to, unsigned size, void *owner)
{
    lock(&fake_lock);
    Error e = ping_error;
    CHECK(owner && to->port == 0 && pings_sent < FAKE_PINGS);
    if (e == OK && events_first)
        network_ping_event(d, owner, OK, size * 100);
    if (e == OK && pings_sent < FAKE_PINGS)
        pings[pings_sent++] = (FakePing){ .owner = events_first ? NULL : owner, .size = size, .to = *to };
    unlock(&fake_lock);
    return e;
}

static Error cancel_fake(Device *d, void *owner)
{
    (void)d;
    lock(&fake_lock);
    for (int i = 0; i < pings_sent; i++)
        if (pings[i].owner == owner) {
            pings[i].owner = NULL;
            atomic_fetch_add(&cancels, 1);
        }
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
    for (int i = 0; i < SLOTS; i++) {
        if (fakes[i].open)
            forget_messages(&fakes[i]);
        fakes[i].open = false;
    }
    memset(searches, 0, sizeof searches);
    memset(pings, 0, sizeof pings);
    pings_sent = 0;
    atomic_store(&fakes_open, 0);
    fake_device = NULL;
    unlock(&fake_lock);
}

static NetworkDriver fake_driver = {
    .common = { .part = { .name = "fake" }, .type = "network", .start = start_fake, .stop = stop_fake },
    .find_address = find_address_fake,
    .find_name = find_name_fake,
    .ping = ping_fake,
    .cancel = cancel_fake,
    .connect = connect_fake,
    .serve = serve_fake,
    .accept = accept_fake,
    .open_udp = open_udp_fake,
    .send_to = send_to_fake,
    .receive_from = receive_from_fake,
    .end_sending = end_sending_fake,
    .set_option = set_option_fake,
    .send = send_fake,
    .receive = receive_fake,
    .close = close_fake,
    .local_address = local_address_fake,
    .interfaces = interfaces_fake,
    .set_interface = set_interface_fake,
    .set_name = set_name_fake,
};
static Driver *const fake_drivers[] = { &fake_driver.common, NULL };

static Error start_fake(void)
{
    lock(&fake_lock); /* before the device is there, since the module may give another at once */
    fake_ethernet = (NetworkInterface){ .name = "ethernet", .automatic = true };
    unlock(&fake_lock);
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

/* The router gives these addresses to Ethernet, or its cable is taken out. */
static inline void set_ethernet(bool connected)
{
    lock(&fake_lock);
    fake_ethernet.connected = connected;
    if (fake_ethernet.automatic) {
        fake_ethernet = (NetworkInterface){ .name = "ethernet", .automatic = true, .connected = connected };
        if (connected) {
            fake_ethernet.address = (NetworkAddress){ .bytes = { 10, 0, 0, 100 } };
            fake_ethernet.gateway = (NetworkAddress){ .bytes = { 10, 0, 0, 1 } };
            fake_ethernet.name_server = (NetworkAddress){ .bytes = { 10, 0, 0, 2 } };
            fake_ethernet.prefix = 24;
        }
    }
    network_interfaces_changed_event(fake_device);
    unlock(&fake_lock);
}

static inline void set_told_error(Error e)
{
    lock(&fake_lock);
    set_error = e;
    unlock(&fake_lock);
}

static inline bool tells(const char *expected)
{
    lock(&fake_lock);
    bool same = strcmp(told, expected) == 0;
    unlock(&fake_lock);
    return same;
}

/* Were exactly these the calls since the last time? */
static inline bool was_told(const char *expected)
{
    lock(&fake_lock);
    bool same = strcmp(told, expected) == 0;
    if (!same)
        test_print(told);
    told[0] = '\0';
    unlock(&fake_lock);
    return same;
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

/* The ping with this number, from 0, gets its answer. */
static inline void answer_ping(int number, Error e, uint32_t us)
{
    lock(&fake_lock);
    CHECK(number < pings_sent && pings[number].owner);
    void *owner = pings[number].owner;
    pings[number].owner = NULL;
    network_ping_event(fake_device, owner, e, us);
    unlock(&fake_lock);
}

/* How many still wait for an answer. */
static inline int pings_waiting(void)
{
    int count = 0;

    lock(&fake_lock);
    for (int i = 0; i < pings_sent; i++)
        count += pings[i].owner != NULL;
    unlock(&fake_lock);
    return count;
}

static inline void forget_pings(void)
{
    lock(&fake_lock);
    pings_sent = 0;
    unlock(&fake_lock);
}

static inline void set_ping_error(Error e)
{
    lock(&fake_lock);
    ping_error = e;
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

/* Was the last one opened with this address of ours? */
static inline bool last_is_at(const NetworkAddress *here)
{
    lock(&fake_lock);
    bool same = memcmp(last_fake->here.bytes, here->bytes, 4) == 0 && last_fake->here.port == here->port;
    unlock(&fake_lock);
    return same;
}

/* So many visitors come to this port. */
static inline void visit(uint16_t port, unsigned count)
{
    NetworkConnection *server = NULL;

    lock(&fake_lock);
    for (int i = 0; i < SLOTS; i++)
        if (fakes[i].open && fakes[i].port == port && !fakes[i].connected)
            server = &fakes[i];
    CHECK(server);
    if (server) {
        server->visitors += count;
        if (server->wants_data)
            network_visitor_event(fake_device, server->owner);
        server->wants_data = false;
    }
    unlock(&fake_lock);
}

/* The open UDP port with this number. With the lock. */
static inline NetworkConnection *find_udp(uint16_t port)
{
    for (int i = 0; i < SLOTS; i++)
        if (fakes[i].open && fakes[i].udp && fakes[i].port == port)
            return &fakes[i];
    CHECK(!"nobody has this UDP port");
    test_end();
    return NULL;
}

/* A message comes to this port, from 10.0.0.<last>. */
static inline void arrive_udp(uint16_t port, uint8_t last, uint16_t from_port, const void *bytes, size_t size)
{
    lock(&fake_lock);
    put_message(find_udp(port), &(NetworkAddress){ .bytes = { 10, 0, 0, last }, .port = from_port }, bytes,
                size);
    unlock(&fake_lock);
}

/* When it isn't full any more, who was refused is told. */
static inline void set_udp_full(bool full)
{
    lock(&fake_lock);
    udp_full = full;
    for (int i = 0; i < SLOTS && !full; i++)
        if (fakes[i].open && fakes[i].udp && fakes[i].wants_room) {
            fakes[i].wants_room = false;
            network_room_event(fake_device, fakes[i].owner);
        }
    unlock(&fake_lock);
}

/* How many still wait to be accepted. */
static inline unsigned visitors_waiting(uint16_t port)
{
    unsigned count = 0;

    lock(&fake_lock);
    for (int i = 0; i < SLOTS; i++)
        if (fakes[i].open && fakes[i].port == port && !fakes[i].connected)
            count = fakes[i].visitors;
    unlock(&fake_lock);
    return count;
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
