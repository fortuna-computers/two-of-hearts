#include "net/server.h"

#include <stdio.h>
#include <string.h>

#include "log.h"
#include "net/connection.h"
#include "net/internal.h"
#include "process.h"
#include "resolver.h"

#define WAITING 8 /* visitors that weren't read; the others wait in the driver */
#define MESSAGE_SIZE (ADDRESS_SIZE + 40) /* the visitor's address and the path of its connection */

/* ---- Visitors ---- */

void server_has_visitor(const void *owner)
{
    lock(&net_lock);
    Entry *e = entry_find_owner(owner);
    if (e)
        entry_give_work(e);
    unlock(&net_lock);
}

/* The first one that wasn't read, or NULL. *count: how many there are. With net_lock. */
static Entry *find_unread(const Entry *server, unsigned *count)
{
    Entry *first = NULL;

    *count = 0;
    for (Entry *v = NULL; (v = entry_next_visitor(v, server));)
        if (connection_is_unread(v)) {
            (*count)++;
            if (!first)
                first = v;
        }
    return first;
}

/* Puts the visitor in the list, still without a name, and begins the call that accepts it. NULL: not now.
 * With net_lock. */
static NetworkConnection *begin_accept(Entry *server, Entry *visitor, Device **d)
{
    unsigned waiting;

    find_unread(server, &waiting);
    if (server->state != SERVING || waiting >= WAITING || !entries_have_room())
        return NULL;
    NetworkConnection *driver = entry_begin_call(server, d);
    if (driver) {
        entry_add(visitor); /* without a name it can't exist already */
        visitor->owner = net_new_owner();
    }
    return driver;
}

/* The driver has given it. False: the driver went away meanwhile. */
static bool take_visitor(Entry *server, Entry *visitor, const void *owner, NetworkConnection *driver,
                         const NetworkAddress *from, const NetworkAddress *here)
{
    lock(&net_lock);
    bool taken = visitor->owner == owner;
    if (taken) {
        visitor->driver = driver; /* its events may have come already */
        address_to_text(from, visitor->address);
        address_to_text(here, visitor->from);
        entry_show(visitor);
        entry_set_limit(visitor);
        resolver_ready(&server->data.resource);
    }
    unlock(&net_lock);
    return taken;
}

/* The next one that waits in the driver. False: there is none, or it must wait there. With `calling`. */
static bool accept_next(Entry *server)
{
    Entry *visitor = connection_new_visitor(server);
    NetworkConnection *given = NULL;
    NetworkAddress from, here = { 0 };
    Device *d;

    if (!visitor)
        return false;
    lock(&net_lock);
    NetworkConnection *driver = begin_accept(server, visitor, &d);
    void *owner = visitor->owner;
    entry_hold(visitor);
    unlock(&net_lock);
    if (!driver) {
        entry_free(visitor);
        return false;
    }
    Error e = network_accept(d, driver, owner, &given, &from);
    if (e == OK && network_local_address(d, given, &here) != OK)
        here = (NetworkAddress){ .port = server->port }; /* it has just broken, which an event tells */
    net_end(d);
    bool taken = e == OK && take_visitor(server, visitor, owner, given, &from, &here);
    if (!taken)
        entry_end(visitor, false);
    entry_release(visitor);
    if (e != OK && e != ERROR_NETWORK_TRY_LATER && e != ERROR_NO_MEMORY)
        log_error("net", "port %u: a visitor: %s", server->port, error_text(e));
    return taken;
}

static void run_server(Entry *server)
{
    while (accept_next(server))
        ;
}

/* ---- `data` ---- */

static Error give_message(const Entry *visitor, char *to, size_t size, size_t *got, char *sender)
{
    char message[MESSAGE_SIZE];
    int length = snprintf(message, sizeof message, "%s /net/tcp/connections/%s", visitor->address,
                          visitor->name);

    *got = (size_t)length;
    if (*got > size)
        return ERROR_STREAM_MESSAGE_TOO_LONG;
    memcpy(to, message, *got);
    if (sender)
        snprintf(sender, SENDER_SIZE, "%s", visitor->address);
    return OK;
}

static Error read_data(Resource *resource, uint64_t *position, void *to, size_t size, size_t *got,
                       char *sender)
{
    Entry *server = entry_of(resource);
    unsigned count;

    (void)position;
    *got = 0;
    lock(&net_lock);
    Entry *visitor = find_unread(server, &count);
    Error e = entry_check(server);
    if (e == OK && !visitor)
        e = ERROR_NOTHING_NOW;
    if (e == OK && to)
        e = give_message(visitor, to, size, got, sender);
    if (e == OK && to) {
        connection_set_read(visitor);
        entry_give_work(server); /* there is a place for another one */
    }
    unlock(&net_lock);
    return e;
}

/* ---- `settings` ---- */

static Error get_setting(Resource *resource, const char *key, DbValue *value)
{
    lock(&net_lock);
    Error e = entry_get(entry_of(resource), key, value);
    unlock(&net_lock);
    return e;
}

/* ---- Making and ending ---- */

/* The visitors that nobody has opened go with it; the others stay. */
static void server_ended(Entry *server)
{
    Entry *visitor;

    lock(&net_lock);
    if (server->id != 0)
        net_servers_changed(server->port);
    while ((visitor = entry_next_visitor(NULL, server))) {
        entry_hold(visitor);
        unlock(&net_lock);
        entry_end(visitor, true);
        lock(&net_lock);
        visitor->server = NULL;
        unlock(&net_lock);
        entry_release(visitor);
        lock(&net_lock);
    }
    unlock(&net_lock);
}

static Entry *create(const char *name)
{
    static const char keys[] = "state\0error\0port\0program\0";
    Entry *e = mem_alloc(sizeof *e);

    if (!e)
        return NULL;
    memset(e, 0, sizeof *e);
    if (!entry_init(e, name, NULL)) {
        entry_free(e);
        return NULL;
    }
    e->data.resource.read = read_data;
    e->settings.resource.get = get_setting;
    e->keys = keys;
    e->run = run_server;
    e->ended = server_ended;
    e->program = process_current();
    return e;
}

/* The port, before programs see it. With `calling`. */
static Error take_port(Entry *e, uint16_t port, void *owner)
{
    NetworkConnection *driver;
    NetworkAddress here;
    Device *d;

    if (net_begin(&d) != OK)
        return ERROR_NETWORK_NONE;
    Error error = network_serve(d, port, owner, &driver);
    if (error == OK) {
        error = network_local_address(d, driver, &here);
        if (error != OK)
            network_close(d, driver);
    }
    net_end(d);
    if (error != OK)
        return error;
    lock(&net_lock);
    if (e->owner == owner) {
        e->driver = driver;
        e->port = here.port;
    } else {
        error = ERROR_NETWORK_CONNECTION_LOST; /* the driver went away meanwhile */
    }
    unlock(&net_lock);
    return error;
}

/* With net_lock. */
static Error show(Entry *e, Resource **data)
{
    if (!entry_show(e))
        return ERROR_NO_MEMORY;
    e->state = SERVING;
    net_servers_changed(e->port);
    if (data)
        *data = entry_use_data(e);
    else
        entry_set_limit(e);
    entry_give_work(e); /* somebody may have come already */
    return OK;
}

/* data: NULL if somebody opens it later. */
static Error serve(const char *name, uint16_t port, Resource **data)
{
    Entry *e = create(name);

    if (!e)
        return ERROR_NO_MEMORY;
    lock(&net_lock);
    Error error = entries_have_room() ? entry_add(e) : ERROR_NO_MEMORY;
    if (error != OK) {
        unlock(&net_lock);
        entry_free(e);
        return error;
    }
    entry_hold(e);
    void *owner = e->owner = net_new_owner();
    unlock(&net_lock);

    lock(&e->calling);
    error = take_port(e, port, owner);
    lock(&net_lock);
    if (error == OK && e->owner != owner)
        error = ERROR_NETWORK_CONNECTION_LOST;
    if (error == OK)
        error = show(e, data);
    unlock(&net_lock);
    unlock(&e->calling);
    if (error != OK)
        entry_end(e, false);
    entry_release(e);
    return error;
}

Error server_open_new(uint16_t port, Resource **data)
{
    return serve(NULL, port, data);
}

Error server_create(const char *name, uint16_t port)
{
    return serve(name, port, NULL);
}
