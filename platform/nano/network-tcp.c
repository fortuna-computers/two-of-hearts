/* The network's TCP: the driver's calls, and lwIP's callbacks, which send the events. */
#include "log.h"
#include "lwip/priv/tcp_priv.h" /* tcp_tw_pcbs */
#include "network_internal.h"

#define SERVER_QUEUE 16 /* visitors not yet accepted */
#define POLL_TICKS 2    /* of half a second */

/* ---- What lwIP tells, in its thread and with its lock ---- */

/* No callback comes any more. What happens to the tcp_pcb is up to the caller. */
static struct tcp_pcb *detach(NetworkConnection *c)
{
    struct tcp_pcb *pcb = c->tcp;

    tcp_arg(pcb, NULL);
    tcp_recv(pcb, NULL);
    tcp_sent(pcb, NULL);
    tcp_err(pcb, NULL);
    tcp_poll(pcb, NULL, 0);
    c->tcp = NULL;
    return pcb;
}

/* Once both sides have ended, lwIP keeps the tcp_pcb for two minutes and then frees it without a
 * callback. Nothing needs it any more. */
static void forget_if_over(NetworkConnection *c)
{
    if (c->tcp->state == TIME_WAIT)
        detach(c);
}

static void free_received(NetworkConnection *c)
{
    if (c->received)
        pbuf_free(c->received);
    c->received = NULL;
}

/* Not for a visitor that nobody has accepted: it has no owner yet. */
static void tell_data(NetworkConnection *c)
{
    if (!c->wants_data || c->server)
        return;
    c->wants_data = false;
    network_data_event(c->device, c->owner);
}

static void tell_room(NetworkConnection *c)
{
    if (!c->wants_room || !c->tcp || tcp_sndbuf(c->tcp) == 0)
        return;
    c->wants_room = false;
    network_room_event(c->device, c->owner);
}

static void shut_down(NetworkConnection *c)
{
    err_t e = tcp_shutdown(c->tcp, 0, 1);

    if (e != ERR_OK)
        log_error("network", "ending a connection's sending: lwIP's error %d", e);
}

static err_t connected(void *arg, struct tcp_pcb *pcb, err_t error)
{
    NetworkConnection *c = arg;

    (void)pcb;
    (void)error; /* always ERR_OK */
    lock(&network_lock);
    c->connecting = false;
    if (c->ended)
        shut_down(c);
    network_connected_event(c->device, c->owner);
    unlock(&network_lock);
    return ERR_OK;
}

/* data is NULL when the other side has ended. */
static err_t data_arrived(void *arg, struct tcp_pcb *pcb, struct pbuf *data, err_t error)
{
    NetworkConnection *c = arg;

    (void)pcb;
    (void)error; /* always ERR_OK */
    lock(&network_lock);
    if (!data) {
        c->other_ended = true;
        forget_if_over(c);
    } else if (c->received) {
        pbuf_cat(c->received, data); /* the window keeps it below 64 KB */
    } else {
        c->received = data;
    }
    tell_data(c);
    unlock(&network_lock);
    return ERR_OK;
}

static err_t data_acknowledged(void *arg, struct tcp_pcb *pcb, u16_t size)
{
    NetworkConnection *c = arg;

    (void)pcb;
    (void)size;
    lock(&network_lock);
    forget_if_over(c);
    tell_room(c);
    unlock(&network_lock);
    return ERR_OK;
}

/* When a send found no memory with nothing on its way, no acknowledgement comes. */
static err_t second_passed(void *arg, struct tcp_pcb *pcb)
{
    NetworkConnection *c = arg;

    (void)pcb;
    lock(&network_lock);
    tell_room(c);
    unlock(&network_lock);
    return ERR_OK;
}

static void remove_visitor(NetworkConnection *c)
{
    NetworkConnection **at = &c->server->visitors;

    while (*at != c)
        at = &(*at)->next;
    *at = c->next;
    c->server = NULL;
}

/* The connection is over, and lwIP has freed its tcp_pcb. */
static void connection_ended(void *arg, err_t error)
{
    NetworkConnection *c = arg;

    lock(&network_lock);
    c->tcp = NULL;
    if (error == ERR_CLSD) {
        /* Both sides had ended: what was received can still be read. */
    } else if (c->server) {
        free_received(c);
        remove_visitor(c);
        mem_free(c);
    } else {
        Error reason = !c->connecting       ? ERROR_NETWORK_CONNECTION_LOST
                       : error == ERR_RST ? ERROR_NETWORK_REFUSED
                                          : ERROR_NETWORK_UNREACHABLE;

        free_received(c);
        c->failed = true;
        c->connecting = false;
        network_failed_event(c->device, c->owner, reason);
    }
    unlock(&network_lock);
}

static void attach(NetworkConnection *c, struct tcp_pcb *pcb)
{
    c->tcp = pcb;
    tcp_arg(pcb, c);
    tcp_recv(pcb, data_arrived);
    tcp_sent(pcb, data_acknowledged);
    tcp_err(pcb, connection_ended);
    tcp_poll(pcb, second_passed, POLL_TICKS);
}

static err_t visitor_arrived(void *arg, struct tcp_pcb *pcb, err_t error)
{
    NetworkConnection *server = arg;

    if (error != ERR_OK || !pcb) /* lwIP had no memory for it, and has given it up */
        return ERR_OK;

    NetworkConnection *c = mem_alloc(sizeof *c);
    if (!c)
        return ERR_MEM; /* lwIP resets it */
    *c = (NetworkConnection){
        .kind = KIND_TCP,
        .device = server->device,
        .wants_data = true,
        .local = network_from_lwip(&pcb->local_ip, pcb->local_port),
        .other = network_from_lwip(&pcb->remote_ip, pcb->remote_port),
        .server = server,
    };

    lock(&network_lock);
    NetworkConnection **at = &server->visitors;
    while (*at)
        at = &(*at)->next;
    *at = c;
    attach(c, pcb);
    tcp_backlog_delayed(pcb); /* it counts in SERVER_QUEUE until it is accepted */
    network_visitor_event(server->device, server->owner);
    unlock(&network_lock);
    return ERR_OK;
}

/* ---- Opening ---- */

/* Takes both locks, also on an error, with the tcp_pcb in the new connection. It is made between
 * the two: to have room for it, lwIP may break another connection, whose callback takes the
 * second. */
static Error enter_with_new(Kind kind, Device *d, void *owner, NetworkConnection **out)
{
    LOCK_TCPIP_CORE();
    struct tcp_pcb *pcb = tcp_new_ip_type(IPADDR_TYPE_V4);
    lock(&network_lock);
    if (!pcb)
        return ERROR_NO_MEMORY;

    Error e = network_add(kind, d, owner, out);
    if (e == OK)
        (*out)->tcp = pcb;
    else
        tcp_abort(pcb);
    return e;
}

/* For one that couldn't be opened. */
static void give_up(NetworkConnection *c)
{
    tcp_abort(detach(c));
    network_remove(c);
}

/* Whether a and b are the two ends `from` and `to`, whose address can be any in `from`. */
static bool is_between(const ip_addr_t *a, uint16_t a_port, const ip_addr_t *b, uint16_t b_port,
                       const NetworkAddress *from, const NetworkAddress *to)
{
    const ip_addr_t from_ip = network_to_lwip(from), to_ip = network_to_lwip(to);

    return a_port == from->port && b_port == to->port && ip_addr_eq(b, &to_ip) &&
           (ip_addr_isany(&from_ip) || ip_addr_eq(a, &from_ip));
}

/* What lwIP keeps for two minutes of an old connection between the same two ports would refuse the
 * new one, or, when the other side is this computer too, never answer it. */
static void forget_old_ones(const NetworkAddress *from, const NetworkAddress *to)
{
    struct tcp_pcb *next;

    for (struct tcp_pcb *pcb = tcp_tw_pcbs; pcb; pcb = next) {
        const ip_addr_t *here = &pcb->local_ip, *there = &pcb->remote_ip;

        next = pcb->next;
        if (is_between(here, pcb->local_port, there, pcb->remote_port, from, to) ||
            is_between(there, pcb->remote_port, here, pcb->local_port, from, to))
            tcp_abort(pcb); /* only frees it: it has no callbacks (forget_if_over) */
    }
}

/* With the locks held. The address and port that a connection comes from. */
static Error come_from(NetworkConnection *c, const NetworkAddress *from,
                       const NetworkAddress *to)
{
    const ip_addr_t address = network_to_lwip(from);
    Error e = network_check_here(from);

    if (e != OK)
        return e;
    if (from->port)
        forget_old_ones(from, to);
    /* Not refused for old connections to other places. */
    ip_set_option(c->tcp, SOF_REUSEADDR);
    return network_error(tcp_bind(c->tcp, &address, from->port), "tcp_bind");
}

Error network_tcp_connect(Device *d, const NetworkAddress *from, const NetworkAddress *to,
                          void *owner, NetworkConnection **out)
{
    NetworkConnection *c;

    if (to->v6)
        return ERROR_NOT_SUPPORTED;
    if (to->port == 0)
        return ERROR_BAD_REQUEST;

    ip_addr_t address = network_to_lwip(to);
    Error e = enter_with_new(KIND_TCP, d, owner, &c);
    if (e == OK) {
        attach(c, c->tcp);
        c->connecting = true;
        c->other = *to;
        if (from)
            e = come_from(c, from, to);
        if (e == OK)
            e = network_error(tcp_connect(c->tcp, &address, to->port, connected), "tcp_connect");
        if (e == OK) {
            c->local = network_from_lwip(&c->tcp->local_ip, c->tcp->local_port);
            *out = c;
        } else {
            give_up(c);
        }
    }
    network_leave();
    return e;
}

/* With the locks held. */
static Error listen_on(NetworkConnection *c, const NetworkAddress *at)
{
    const ip_addr_t address = network_to_lwip(at);
    Error e = network_check_here(at);
    err_t reason;

    if (e != OK)
        return e;
    /* Not refused for the old connections of a server that ended. lwIP then lets two servers
     * bind the same port, and refuses the second in tcp_listen. */
    ip_set_option(c->tcp, SOF_REUSEADDR);
    reason = tcp_bind(c->tcp, &address, at->port);
    if (reason != ERR_OK)
        return network_error(reason, "tcp_bind");

    struct tcp_pcb *listener = tcp_listen_with_backlog_and_err(c->tcp, SERVER_QUEUE, &reason);
    if (!listener)
        return network_error(reason, "tcp_listen");
    c->tcp = listener; /* the other one is freed */
    c->local = network_from_lwip(&listener->local_ip, listener->local_port);
    tcp_arg(listener, c);
    tcp_accept(listener, visitor_arrived);
    return OK;
}

Error network_tcp_serve(Device *d, const NetworkAddress *at, void *owner, NetworkConnection **out)
{
    NetworkConnection *c;
    Error e = enter_with_new(KIND_SERVER, d, owner, &c);

    if (e == OK) {
        e = listen_on(c, at);
        if (e == OK)
            *out = c;
        else
            give_up(c);
    }
    network_leave();
    return e;
}

Error network_tcp_accept(Device *d, NetworkConnection *server, void *owner,
                         NetworkConnection **out, NetworkAddress *from)
{
    Error e = OK;

    (void)d;
    network_enter();
    if (server->kind != KIND_SERVER) {
        e = ERROR_BAD_REQUEST;
    } else if (!server->visitors) {
        e = ERROR_NETWORK_TRY_LATER;
    } else if (network_full()) {
        e = ERROR_NO_MEMORY; /* the visitor stays */
    } else {
        NetworkConnection *c = server->visitors;

        remove_visitor(c);
        tcp_backlog_accepted(c->tcp);
        c->owner = owner;
        network_link(c);
        *from = c->other;
        *out = c;
        if (c->received || c->other_ended)
            tell_data(c);
    }
    network_leave();
    return e;
}

/* ---- Data ---- */

/* Why a send or receive can't be done now, or OK. */
static Error state_of(const NetworkConnection *c)
{
    if (c->kind != KIND_TCP)
        return ERROR_BAD_REQUEST;
    if (c->failed)
        return ERROR_NETWORK_CONNECTION_LOST;
    if (c->connecting)
        return ERROR_NETWORK_TRY_LATER;
    return OK;
}

Error network_tcp_send(Device *d, NetworkConnection *c, const void *from, size_t size,
                       size_t *sent)
{
    (void)d;
    *sent = 0;
    network_enter();
    Error e = state_of(c);
    if (e == OK && c->ended)
        e = ERROR_BAD_REQUEST;
    if (e == OK && size > 0) {
        size_t room = tcp_sndbuf(c->tcp);
        u16_t now = (u16_t)(size < room ? size : room);
        err_t reason = now ? tcp_write(c->tcp, from, now, TCP_WRITE_FLAG_COPY) : ERR_MEM;

        if (reason == ERR_MEM) {
            e = ERROR_NETWORK_TRY_LATER;
        } else {
            e = network_error(reason, "tcp_write");
            if (e == OK) {
                *sent = now;
                tcp_output(c->tcp); /* if it fails, lwIP tries again by itself */
            }
        }
    }
    if (e == ERROR_NETWORK_TRY_LATER)
        c->wants_room = true;
    network_leave();
    return e;
}

Error network_tcp_receive(Device *d, NetworkConnection *c, void *to, size_t size, size_t *got)
{
    (void)d;
    *got = 0;
    network_enter();
    Error e = state_of(c);
    if (e == OK && size > 0) {
        if (c->received) {
            size_t waiting = c->received->tot_len;
            u16_t now = (u16_t)(size < waiting ? size : waiting);

            pbuf_copy_partial(c->received, to, now, 0);
            c->received = pbuf_free_header(c->received, now);
            /* Only now may the other side send as much again. */
            if (c->tcp)
                tcp_recved(c->tcp, now);
            *got = now;
        } else if (!c->other_ended) {
            e = ERROR_NETWORK_TRY_LATER;
        }
    }
    if (e == ERROR_NETWORK_TRY_LATER)
        c->wants_data = true;
    network_leave();
    return e;
}

Error network_tcp_end_sending(Device *d, NetworkConnection *c)
{
    Error e = OK;

    (void)d;
    network_enter();
    if (c->kind != KIND_TCP) {
        e = ERROR_BAD_REQUEST;
    } else if (c->failed) {
        e = ERROR_NETWORK_CONNECTION_LOST;
    } else if (!c->ended) {
        c->ended = true;
        if (!c->connecting) /* otherwise connected() does it */
            shut_down(c);
    }
    network_leave();
    return e;
}

/* ---- Options ---- */

static bool is_option(const NetworkConnection *c, NetworkOption option)
{
    return c->kind == KIND_TCP && (option == NETWORK_KEEPALIVE || option == NETWORK_NO_DELAY);
}

static void apply_option(struct tcp_pcb *pcb, NetworkOption option, bool on)
{
    if (option == NETWORK_KEEPALIVE && on)
        ip_set_option(pcb, SOF_KEEPALIVE);
    else if (option == NETWORK_KEEPALIVE)
        ip_reset_option(pcb, SOF_KEEPALIVE);
    else if (on)
        tcp_nagle_disable(pcb);
    else
        tcp_nagle_enable(pcb);
}

Error network_tcp_set_option(Device *d, NetworkConnection *c, NetworkOption option, int value)
{
    Error e = OK;

    (void)d;
    network_enter();
    if (!is_option(c, option) || (value != 0 && value != 1)) {
        e = ERROR_BAD_REQUEST;
    } else {
        c->options[option] = value;
        if (c->tcp)
            apply_option(c->tcp, option, value);
    }
    network_leave();
    return e;
}

Error network_tcp_get_option(Device *d, NetworkConnection *c, NetworkOption option, int *value)
{
    Error e = OK;

    (void)d;
    lock(&network_lock);
    if (is_option(c, option))
        *value = c->options[option];
    else
        e = ERROR_BAD_REQUEST;
    unlock(&network_lock);
    return e;
}

/* ---- Closing ---- */

static void close_connection(NetworkConnection *c, bool reset)
{
    free_received(c);
    if (!c->tcp)
        return;
    struct tcp_pcb *pcb = detach(c);
    /* Not tcp_close: with unread data that resets the connection, and what is still to be sent
     * would be lost. */
    if (reset || tcp_close_ext(pcb, 0) != ERR_OK)
        tcp_abort(pcb);
}

static void close_server(NetworkConnection *server)
{
    while (server->visitors) {
        NetworkConnection *c = server->visitors;

        remove_visitor(c);
        close_connection(c, true);
        mem_free(c);
    }
    tcp_close(server->tcp); /* never fails for a server */
}

void network_tcp_close(NetworkConnection *c, bool reset)
{
    if (c->kind == KIND_SERVER)
        close_server(c);
    else
        close_connection(c, reset);
}
