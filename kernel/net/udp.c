#include "net/udp.h"

#include <stdio.h>
#include <string.h>

#include "net/begin.h"
#include "process.h"
#include "resolver.h"

#define LARGEST 65507 /* bytes of data in one message: 65,535 without the headers of IPv4 and UDP */

/* A stream that sends to one address from a server's port. It isn't in the list. */
typedef struct Answer Answer;
struct Answer {
    Resource resource; /* first */
    Entry *server;     /* it is one of its users */
    NetworkAddress to;
    Answer *next;
};

/* A client or a server. */
typedef struct {
    Entry entry;       /* first */
    NetworkAddress to; /* of a client. Doesn't change once it is OPEN */
    Answer *answers;   /* of a server. net_lock covers it */

    /* One message, which the driver gave: to learn whether there is something, or because it was longer than the
     * reader's memory. With `calling`. */
    bool has_message;
    NetworkAddress sender;
    size_t size;
    uint8_t message[LARGEST]; /* last */
} Udp;

static Udp *udp_of(Resource *resource)
{
    return (Udp *)entry_of(resource);
}

/* ---- Opening: the thread, with `calling` ---- */

static void address_found(void *owner, Error e, const SearchAnswer *found)
{
    Udp *u = owner;

    if (u->entry.state != FINDING)
        return;
    if (e != OK) {
        entry_fail(&u->entry, e);
        return;
    }
    u->to = found->list[0]; /* nobody can tell whether it answers, so the others aren't tried */
    u->to.port = u->entry.to_port;
    address_to_text(&u->to, u->entry.address);
    u->entry.state = CONNECTING;
    entry_give_work(&u->entry);
}

static void open_port(Entry *e)
{
    NetworkAddress here;

    lock(&net_lock);
    e->owner = net_new_owner();
    unlock(&net_lock);
    Error error = begin_port(e, &here);
    lock(&net_lock);
    if (e->state == CONNECTING) { /* still */
        if (error == OK) {
            address_to_text(&here, e->from);
            e->state = OPEN;
            e->room = true;
            entry_changed(e);
        } else {
            entry_fail(e, error);
        }
    }
    unlock(&net_lock);
}

static void run_client(Entry *e)
{
    lock(&net_lock);
    EntryState state = e->state;
    unlock(&net_lock);
    if (state == CONNECTING) {
        open_port(e);
    } else if (state == FAILED) { /* its time was over */
        search_cancel(e);
        entry_close_driver(e);
    }
}

/* ---- Reading ---- */

/* 255.255.255.255 is everybody on the local network, and nobody answers from it. */
static bool is_everybody(const NetworkAddress *a)
{
    static const uint8_t bytes[4] = { 255, 255, 255, 255 };

    return !a->v6 && memcmp(a->bytes, bytes, sizeof bytes) == 0;
}

static bool is_same(const NetworkAddress *a, const NetworkAddress *b)
{
    return a->v6 == b->v6 && a->port == b->port && memcmp(a->bytes, b->bytes, a->v6 ? 16 : 4) == 0;
}

/* Is what the driver gave for this reader? A server hears anyone. */
static bool is_wanted(const Udp *u)
{
    return u->entry.state == SERVING || is_everybody(&u->to) || is_same(&u->sender, &u->to);
}

/* The next message, into `message`. *wanted: it is for this reader. With `calling`. */
static Error receive(Udp *u, bool *wanted)
{
    NetworkConnection *driver;
    Device *d;
    Error e = entry_begin_data(&u->entry, &driver, &d);

    if (e != OK)
        return e;
    e = network_receive_from(d, driver, &u->sender, u->message, LARGEST, &u->size);
    net_end(d);
    if (e != OK)
        return e == ERROR_NETWORK_TRY_LATER ? ERROR_NOTHING_NOW : e;
    lock(&net_lock);
    *wanted = u->size <= LARGEST && is_wanted(u);
    if (*wanted)
        u->entry.received += u->size;
    else
        u->entry.ignored++;
    unlock(&net_lock);
    return OK;
}

/* Is there a message? With `calling`. */
static Error look_for_message(Udp *u)
{
    Error e = u->has_message ? entry_opened(&u->entry.data.resource) : OK;

    while (e == OK && !u->has_message)
        e = receive(u, &u->has_message);
    return e;
}

static Error read_data(Resource *resource, uint64_t *position, void *to, size_t size, size_t *got,
                       char *sender)
{
    Udp *u = udp_of(resource);

    (void)position;
    *got = 0;
    lock(&u->entry.calling);
    Error e = look_for_message(u);
    if (e == OK && to) {
        *got = u->size;
        if (u->size > size) {
            e = ERROR_STREAM_MESSAGE_TOO_LONG;
        } else {
            memcpy(to, u->message, u->size);
            if (sender)
                address_to_text(&u->sender, sender);
            u->has_message = false;
        }
    }
    unlock(&u->entry.calling);
    return e;
}

/* ---- Writing ---- */

/* The driver's part. With `calling`. */
static Error send(Entry *e, const NetworkAddress *to, const void *from, size_t size)
{
    NetworkConnection *driver;
    Device *d;
    Error error = entry_begin_data(e, &driver, &d);

    if (error != OK)
        return error;
    lock(&net_lock);
    e->room_came = false;
    unlock(&net_lock);
    error = network_send_to(d, driver, to, from, size);
    net_end(d);
    lock(&net_lock);
    if (error == OK)
        e->sent += size;
    if (error == ERROR_NETWORK_TRY_LATER && !e->room_came) /* the event may have come before the call's end */
        e->room = false;
    unlock(&net_lock);
    return error == ERROR_NETWORK_TRY_LATER ? ERROR_NOTHING_NOW : error;
}

/* One whole message, through this client or server. Several may write at once through a server. */
static Error write_to(Entry *e, const NetworkAddress *to, const void *from, size_t size, size_t *written)
{
    Error error;

    *written = 0;
    if (size > LARGEST)
        return ERROR_BAD_REQUEST;
    if (!from) {
        lock(&net_lock);
        error = entry_check(e);
        if (error == OK && !e->room)
            error = ERROR_NOTHING_NOW;
        unlock(&net_lock);
        return error;
    }
    lock(&e->calling);
    error = send(e, to, from, size);
    unlock(&e->calling);
    if (error == OK)
        *written = size;
    return error;
}

static Error write_data(Resource *resource, const void *from, size_t size, size_t *written)
{
    Udp *u = udp_of(resource);

    return write_to(&u->entry, &u->to, from, size, written);
}

/* ---- Answers of a server ---- */

static Error write_answer(Resource *resource, const void *from, size_t size, size_t *written)
{
    const Answer *a = (Answer *)resource;

    return write_to(a->server, &a->to, from, size, written);
}

static void close_answer(Resource *resource)
{
    Answer *a = (Answer *)resource;
    Answer **link = &((Udp *)a->server)->answers;

    lock(&net_lock);
    while (*link != a)
        link = &(*link)->next;
    *link = a->next;
    unlock(&net_lock);
    entry_release(a->server);
    mem_free(a);
}

/* With net_lock. */
static void wake_answers(Entry *e)
{
    for (Answer *a = ((Udp *)e)->answers; a; a = a->next)
        resolver_ready(&a->resource);
}

/* The port before the "/", and the address after it. */
static bool read_answer_path(const char *path, uint16_t *port, NetworkAddress *to)
{
    char number[6]; /* "65535" */
    size_t length = strcspn(path, "/");
    Destination destination;

    if (length >= sizeof number || !path[length])
        return false;
    memcpy(number, path, length);
    number[length] = '\0';
    if (!port_from_text(number, port) || !destination_from_text(path + length + 1, &destination) ||
        destination.host[0])
        return false;
    *to = destination.address;
    return true;
}

Error udp_open_answer(const char *path, Resource **resource)
{
    NetworkAddress to;
    uint16_t port;

    if (!read_answer_path(path, &port, &to))
        return ERROR_FILE_NOT_FOUND;
    Answer *a = mem_alloc(sizeof *a);
    if (!a)
        return ERROR_NO_MEMORY;
    *a = (Answer){ .resource = { .type = RESOURCE_STREAM, .write = write_answer, .close = close_answer },
                   .to = to };
    lock(&net_lock);
    Entry *server = entry_find_server(NET_UDP, port);
    if (server) {
        entry_hold(server);
        a->server = server;
        a->next = ((Udp *)server)->answers;
        ((Udp *)server)->answers = a;
    }
    unlock(&net_lock);
    if (!server) {
        mem_free(a);
        return ERROR_FILE_NOT_FOUND;
    }
    *resource = &a->resource;
    return OK;
}

/* ---- Making and ending ---- */

static void client_ended(Entry *e)
{
    search_cancel(e);
}

static void server_ended(Entry *e)
{
    lock(&net_lock);
    if (e->id != 0)
        net_servers_changed(NET_UDP, e->port);
    unlock(&net_lock);
}

/* A server has nothing for the thread. */
static void run_server(Entry *e)
{
    (void)e;
}

static Entry *create(const char *name, const char *to)
{
    Udp *u = mem_alloc(sizeof *u);

    if (!u)
        return NULL;
    memset(u, 0, offsetof(Udp, message));
    if (!entry_init(&u->entry, NET_UDP, name, to)) {
        entry_free(&u->entry);
        return NULL;
    }
    u->entry.data.resource.read = read_data;
    u->entry.program = process_current();
    return &u->entry;
}

Entry *udp_new_client(const char *name, const char *to)
{
    static const char keys[] = "state\0error\0from\0to\0address\0program\0";
    Entry *e = create(name, to);

    if (!e)
        return NULL;
    e->data.resource.write = write_data;
    e->keys = keys;
    e->found = address_found;
    e->run = run_client;
    e->ended = client_ended;
    return e;
}

Entry *udp_new_server(const char *name)
{
    static const char keys[] = "state\0error\0from\0port\0program\0";
    Entry *e = create(name, NULL);

    if (!e)
        return NULL;
    e->keys = keys;
    e->run = run_server;
    e->ended = server_ended;
    e->wake = wake_answers;
    e->room = true;
    return e;
}
