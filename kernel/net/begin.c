#include "net/begin.h"

#include "net/connection.h"
#include "net/server.h"
#include "net/udp.h"

/* ---- Connections ---- */

/* Puts it in the list. opened: its `data` is open from now on; without it, it has 30 s. */
static Error put_in_list(Entry *e, bool opened)
{
    lock(&net_lock);
    Error error = entries_have_room() ? entry_add(e) : ERROR_NO_MEMORY;
    if (error == OK) {
        entry_hold(e); /* the caller's */
        entry_show(e);
        if (opened)
            entry_use_data(e);
        else
            entry_set_limit(e);
    }
    unlock(&net_lock);
    if (error != OK)
        entry_free(e);
    return error;
}

/* The caller is one of its users. With `calling`, so that a search can't begin after the end has cancelled it. */
static Error find_address(Entry *e, const Destination *to)
{
    Error error = OK;

    lock(&e->calling);
    lock(&net_lock);
    bool begins = e->state == FINDING; /* or it was removed already */
    e->to_port = to->address.port;
    if (begins && !to->host[0])
        e->found(e, OK, &(SearchAnswer){ .list = &to->address, .count = 1 });
    unlock(&net_lock);
    if (begins && to->host[0])
        error = search_start(to->host, e, e->found);
    unlock(&e->calling);
    return error;
}

static Entry *new_connection(Protocol protocol, const char *name, const char *to)
{
    return protocol == NET_UDP ? udp_new_client(name, to) : connection_new(name, to);
}

Error begin_connection(Protocol protocol, const char *text, Resource **data)
{
    Destination to;

    if (!destination_from_text(text, &to))
        return ERROR_FILE_BAD_NAME;
    Error error = net_check(&to);
    if (error != OK)
        return error;
    Entry *e = new_connection(protocol, NULL, text);
    if (!e)
        return ERROR_NO_MEMORY;
    e->data.resource.opened = entry_opened;
    error = put_in_list(e, true);
    if (error != OK)
        return error;
    error = find_address(e, &to);
    if (error == OK)
        *data = &e->data.resource;
    else
        entry_close_data(&e->data.resource);
    entry_release(e);
    return error;
}

Error begin_created_connection(Protocol protocol, const char *name, const char *text)
{
    Destination to;

    if (!destination_from_text(text, &to))
        return ERROR_BAD_REQUEST;
    Error network = net_check(&to);
    Entry *e = new_connection(protocol, name, text);
    if (!e)
        return ERROR_NO_MEMORY;
    Error error = put_in_list(e, false);
    if (error != OK)
        return error;
    error = network == OK ? find_address(e, &to) : network;
    if (error != OK) {
        lock(&net_lock);
        if (e->state == FINDING)
            entry_fail(e, error);
        unlock(&net_lock);
    }
    entry_release(e);
    return OK;
}

/* ---- Ports ---- */

Error begin_port(Entry *e, uint16_t port, NetworkAddress *here)
{
    const NetworkAddress at = { .port = port }; /* any address of this computer */
    NetworkConnection *driver;
    Device *d;

    lock(&net_lock);
    void *owner = e->owner;
    Error error = net_begin_locked(&d);
    unlock(&net_lock);
    if (error != OK)
        return ERROR_NETWORK_NONE;
    error = e->protocol == NET_UDP ? network_open_udp(d, &at, owner, &driver)
                                   : network_serve(d, &at, owner, &driver);
    if (error == OK) {
        error = network_local_address(d, driver, here);
        if (error != OK)
            network_close(d, driver);
    }
    net_end(d);
    if (error != OK)
        return error;
    lock(&net_lock);
    if (e->owner == owner)
        e->driver = driver;
    else
        error = ERROR_NETWORK_CONNECTION_LOST; /* the driver went away meanwhile */
    unlock(&net_lock);
    return error;
}

/* From now on programs see it. With net_lock. */
static Error show_server(Entry *e, uint16_t port, Resource **data)
{
    e->port = port;
    if (!entry_show(e))
        return ERROR_NO_MEMORY;
    e->state = SERVING;
    net_servers_changed(e->protocol, port);
    if (data)
        *data = entry_use_data(e);
    else
        entry_set_limit(e);
    entry_give_work(e); /* somebody may have come already */
    return OK;
}

Error begin_server(Protocol protocol, const char *name, uint16_t port, Resource **data)
{
    Entry *e = protocol == NET_UDP ? udp_new_server(name) : server_new(name);
    NetworkAddress here;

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
    e->owner = net_new_owner();
    unlock(&net_lock);

    lock(&e->calling);
    error = begin_port(e, port, &here);
    lock(&net_lock);
    if (error == OK && !e->owner) /* the driver went away meanwhile */
        error = ERROR_NETWORK_CONNECTION_LOST;
    if (error == OK)
        error = show_server(e, here.port, data);
    unlock(&net_lock);
    unlock(&e->calling);
    if (error != OK)
        entry_end(e, false);
    entry_release(e);
    return error;
}
