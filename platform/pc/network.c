/* The emulator's network: TCP, UDP and ping through Linux's sockets. Here are the driver's calls
 * for them, the addresses and the errors. network-thread.c has the list of connections and the
 * events, network-names.c the names, network-interfaces.c the interfaces and the cable. */
#include "devices/network.h"

#include <errno.h>
#include <netinet/in.h>
#include <netinet/ip_icmp.h>
#include <netinet/tcp.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "log.h"
#include "network_internal.h"
#include "pc.h"
#include "platform.h"

#define SERVER_QUEUE 16
#define PING_MAX 1472 /* what fits in one Ethernet frame */
#define LAST_LOW_PORT 1023 /* Linux keeps these for the administrator */

static unsigned port_offset;

/* ---- Errors ---- */

/* For what failed at once. port: the one being taken, 0 if the call takes none. */
Error network_error(int reason, const char *call, unsigned port)
{
    switch (reason) {
    case ECONNREFUSED:
        return ERROR_NETWORK_REFUSED;
    case ENETUNREACH:
    case EHOSTUNREACH:
    case ENETDOWN:
    case ETIMEDOUT:
        return ERROR_NETWORK_UNREACHABLE;
    case EADDRINUSE:
        return ERROR_NETWORK_PORT_IN_USE;
    case EAGAIN:
        return ERROR_NETWORK_TRY_LATER;
    case EMSGSIZE:
    case EADDRNOTAVAIL: /* not an address of this PC, or no port is free */
        return ERROR_BAD_REQUEST;
    case EMFILE:
    case ENFILE:
    case ENOBUFS:
    case ENOMEM:
        return ERROR_NO_MEMORY;
    case EACCES:
        if (port) {
            log_error("network", "port %u is not allowed on this PC", port);
            return ERROR_NOT_SUPPORTED;
        }
        break;
    }
    log_error("network", "%s: %s", call, strerror(reason));
    return ERROR_BAD_REQUEST;
}

/* ---- Addresses and ports ---- */

static uint16_t real_port(uint16_t port)
{
    return port >= 1 && port <= LAST_LOW_PORT ? (uint16_t)(port + port_offset) : port;
}

static bool is_loopback(const NetworkAddress *a)
{
    return a->bytes[0] == 127;
}

static struct sockaddr_in to_linux(const NetworkAddress *a)
{
    struct sockaddr_in s = { .sin_family = AF_INET };

    memcpy(&s.sin_addr, a->bytes, 4);
    /* Only on this PC is the other side an emulator, whose low ports are shifted. */
    s.sin_port = htons(is_loopback(a) ? real_port(a->port) : a->port);
    return s;
}

/* This side's: a low port is always shifted. */
static struct sockaddr_in here_to_linux(const NetworkAddress *a)
{
    struct sockaddr_in s = to_linux(a);

    s.sin_port = htons(real_port(a->port));
    return s;
}

static void tell_shifted(uint16_t port)
{
    if (real_port(port) != port)
        log_info("network", "port %u is port %u of the PC", port, real_port(port));
}

static NetworkAddress from_linux(const struct sockaddr_in *s)
{
    NetworkAddress a = { .port = ntohs(s->sin_port) };

    memcpy(a.bytes, &s->sin_addr, 4);
    return a;
}

static uint16_t bound_port(int fd)
{
    struct sockaddr_in s = { 0 };
    socklen_t size = sizeof s;

    getsockname(fd, (struct sockaddr *)&s, &size);
    return ntohs(s.sin_port);
}

/* With the lock held. A sender of this emulator is shown with the port that it asked for. */
static NetworkAddress sender(const struct sockaddr_in *s, bool udp)
{
    NetworkAddress a = from_linux(s);

    if (!is_loopback(&a))
        return a;
    for (NetworkConnection *c = network_connections; c; c = c->next)
        if ((c->kind == KIND_UDP) == udp && c->asked_port && bound_port(c->fd) == a.port) {
            a.port = c->asked_port;
            break;
        }
    return a;
}

/* With the lock held. Without a connection only this PC can be reached. */
static bool cut_off(const NetworkAddress *a)
{
    return !is_loopback(a) && !network_online();
}

/* ---- The calls: opening ---- */

static int new_socket(int type)
{
    return socket(AF_INET, type | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
}

/* With the lock held. The address and port that a connection comes from. */
static Error come_from(NetworkConnection *c, const NetworkAddress *from)
{
    const struct sockaddr_in address = here_to_linux(from);
    const int on = 1;

    /* Otherwise the port is refused for a minute after its last connection. */
    setsockopt(c->fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    if (bind(c->fd, (const struct sockaddr *)&address, sizeof address) != 0)
        return network_error(errno, "bind", real_port(from->port));
    c->asked_port = from->port;
    return OK;
}

/* With the lock held. */
static Error start_connecting(NetworkConnection *c, const struct sockaddr_in *to)
{
    if (connect(c->fd, (const struct sockaddr *)to, sizeof *to) == 0)
        return OK;
    /* EINTR: it goes on by itself, as with EINPROGRESS. */
    if (errno == EINPROGRESS || errno == EINTR)
        return OK;
    /* bind has accepted the address: this port already has a connection to the same place. */
    if (errno == EADDRNOTAVAIL && c->asked_port)
        return ERROR_NETWORK_PORT_IN_USE;
    return network_error(errno, "connect", 0);
}

static Error connect_to(Device *d, const NetworkAddress *from, const NetworkAddress *to,
                        void *owner, NetworkConnection **out)
{
    NetworkConnection *c;
    Error e;

    (void)d;
    if (to->v6 || (from && from->v6))
        return ERROR_NOT_SUPPORTED;
    if (to->port == 0)
        return ERROR_BAD_REQUEST;

    struct sockaddr_in address = to_linux(to);
    int fd = new_socket(SOCK_STREAM);
    if (fd < 0)
        return network_error(errno, "socket", 0);

    lock(&network_lock);
    if (cut_off(to)) {
        close(fd);
        e = ERROR_NETWORK_UNREACHABLE;
    } else {
        e = network_add(KIND_TCP, fd, owner, &c);
    }
    if (e == OK) {
        c->connecting = true;
        c->outside = !is_loopback(to);
        if (from)
            e = come_from(c, from);
        if (e == OK)
            e = start_connecting(c, &address);
        if (e != OK) {
            network_drop(c);
        } else {
            network_watch(c);
            *out = c;
        }
    }
    unlock(&network_lock);
    if (e == OK && from)
        tell_shifted(from->port);
    return e;
}

/* A TCP server or a UDP port. */
static Error open_port(Kind kind, const NetworkAddress *at, void *owner, NetworkConnection **out)
{
    if (at->v6)
        return ERROR_NOT_SUPPORTED;

    int fd = new_socket(kind == KIND_SERVER ? SOCK_STREAM : SOCK_DGRAM);
    const int on = 1;
    NetworkConnection *c;
    Error e;

    if (fd < 0)
        return network_error(errno, "socket", 0);
    setsockopt(fd, SOL_SOCKET, kind == KIND_SERVER ? SO_REUSEADDR : SO_BROADCAST, &on,
               sizeof on);

    struct sockaddr_in address = here_to_linux(at);

    lock(&network_lock);
    e = network_add(kind, fd, owner, &c);
    if (e == OK) {
        if (bind(fd, (struct sockaddr *)&address, sizeof address) != 0)
            e = network_error(errno, "bind", real_port(at->port));
        else if (kind == KIND_SERVER && listen(fd, SERVER_QUEUE) != 0)
            e = network_error(errno, "listen", real_port(at->port));
        if (e != OK) {
            network_drop(c);
        } else {
            c->asked_port = at->port;
            network_watch(c);
            *out = c;
        }
    }
    unlock(&network_lock);
    if (e == OK)
        tell_shifted(at->port);
    return e;
}

static Error serve(Device *d, const NetworkAddress *at, void *owner, NetworkConnection **out)
{
    (void)d;
    return open_port(KIND_SERVER, at, owner, out);
}

static Error open_udp(Device *d, const NetworkAddress *at, void *owner, NetworkConnection **out)
{
    (void)d;
    return open_port(KIND_UDP, at, owner, out);
}

/* With the lock held. The next visitor's socket, or -1 with errno. Those from outside that
 * came without a connection are closed. */
static int accept_one(int server, struct sockaddr_in *address)
{
    for (;;) {
        socklen_t size = sizeof *address;
        int fd = accept4(server, (struct sockaddr *)address, &size, SOCK_NONBLOCK | SOCK_CLOEXEC);

        if (fd < 0 && (errno == EINTR || errno == ECONNABORTED))
            continue;
        if (fd < 0)
            return fd;
        NetworkAddress from = from_linux(address);
        if (!cut_off(&from))
            return fd;
        close(fd);
    }
}

static Error accept_visitor(Device *d, NetworkConnection *server, void *owner,
                            NetworkConnection **out, NetworkAddress *from)
{
    struct sockaddr_in address;
    NetworkConnection *c;
    Error e;
    int fd;

    (void)d;
    lock(&network_lock);
    if (server->kind != KIND_SERVER) {
        e = ERROR_BAD_REQUEST;
    } else if (network_count == NETWORK_CONNECTIONS) {
        e = ERROR_NO_MEMORY; /* before accepting, so that the visitor stays */
    } else {
        fd = accept_one(server->fd, &address);
        e = fd < 0 ? network_error(errno, "accept", 0) : network_add(KIND_TCP, fd, owner, &c);
        if (e == OK) {
            *from = sender(&address, false);
            c->outside = !is_loopback(from);
            c->asked_port = server->asked_port;
            network_watch(c);
            *out = c;
        }
    }
    unlock(&network_lock);
    return e;
}

/* ---- The calls: data ---- */

/* With the lock held. Why a TCP send or receive can't be done now, or OK. */
static Error tcp_state(const NetworkConnection *c)
{
    if (c->kind != KIND_TCP)
        return ERROR_BAD_REQUEST;
    if (c->failed)
        return ERROR_NETWORK_CONNECTION_LOST;
    if (c->connecting)
        return ERROR_NETWORK_TRY_LATER;
    return OK;
}

/* With the lock held. Any error but these few means that the connection broke. */
static Error tcp_error(NetworkConnection *c, int reason)
{
    if (reason == EAGAIN)
        return ERROR_NETWORK_TRY_LATER;
    if (reason == ENOBUFS || reason == ENOMEM)
        return ERROR_NO_MEMORY;
    c->failed = true; /* the thread sends the event */
    return ERROR_NETWORK_CONNECTION_LOST;
}

static Error send_data(Device *d, NetworkConnection *c, const void *from, size_t size,
                       size_t *sent)
{
    (void)d;
    *sent = 0;
    lock(&network_lock);
    Error e = tcp_state(c);
    if (e == OK && c->ended)
        e = ERROR_BAD_REQUEST;
    if (e == OK && size > 0) {
        ssize_t n;

        do {
            n = send(c->fd, from, size, MSG_NOSIGNAL);
        } while (n < 0 && errno == EINTR);
        if (n >= 0)
            *sent = (size_t)n;
        else
            e = tcp_error(c, errno);
    }
    if (e == ERROR_NETWORK_TRY_LATER)
        c->wants_room = true;
    unlock(&network_lock);
    return e;
}

static Error receive_data(Device *d, NetworkConnection *c, void *to, size_t size, size_t *got)
{
    (void)d;
    *got = 0;
    lock(&network_lock);
    Error e = tcp_state(c);
    if (e == OK && size > 0) {
        ssize_t n;

        do {
            n = recv(c->fd, to, size, 0);
        } while (n < 0 && errno == EINTR);
        if (n >= 0)
            *got = (size_t)n;
        else
            e = tcp_error(c, errno);
    }
    unlock(&network_lock);
    return e;
}

static Error send_message(Device *d, NetworkConnection *c, const NetworkAddress *to,
                          const void *from, size_t size)
{
    Error e = OK;

    (void)d;
    if (to->v6)
        return ERROR_NOT_SUPPORTED;
    if (to->port == 0)
        return ERROR_BAD_REQUEST;

    struct sockaddr_in address = to_linux(to);

    lock(&network_lock);
    if (c->kind != KIND_UDP) {
        e = ERROR_BAD_REQUEST;
    } else if (cut_off(to)) {
        e = ERROR_NETWORK_UNREACHABLE;
    } else {
        ssize_t n;

        do {
            n = sendto(c->fd, from, size, MSG_NOSIGNAL, (struct sockaddr *)&address,
                       sizeof address);
        } while (n < 0 && errno == EINTR);
        if (n < 0)
            e = network_error(errno, "sendto", 0);
        if (e == ERROR_NETWORK_TRY_LATER)
            c->wants_room = true;
    }
    unlock(&network_lock);
    return e;
}

bool network_discard_outside(const NetworkConnection *c)
{
    for (;;) {
        struct sockaddr_in address;
        socklen_t size = sizeof address;
        char byte;

        if (recvfrom(c->fd, &byte, 1, MSG_PEEK, (struct sockaddr *)&address, &size) < 0)
            return false;
        NetworkAddress from = from_linux(&address);
        if (!cut_off(&from))
            return true;
        recv(c->fd, &byte, 1, 0);
    }
}

static Error receive_message(Device *d, NetworkConnection *c, NetworkAddress *from, void *to,
                             size_t size, size_t *got)
{
    struct sockaddr_in address;
    Error e = OK;

    (void)d;
    *got = 0;
    lock(&network_lock);
    if (c->kind != KIND_UDP) {
        e = ERROR_BAD_REQUEST;
    } else {
        ssize_t n;

        network_discard_outside(c);
        do {
            socklen_t address_size = sizeof address;
            /* MSG_TRUNC: the result is the message's real size, also when it was cut. */
            n = recvfrom(c->fd, to, size, MSG_TRUNC, (struct sockaddr *)&address,
                         &address_size);
        } while (n < 0 && errno == EINTR);
        if (n < 0) {
            e = network_error(errno, "recvfrom", 0);
        } else {
            *got = (size_t)n;
            *from = sender(&address, true);
        }
    }
    unlock(&network_lock);
    return e;
}

static Error end_sending(Device *d, NetworkConnection *c)
{
    Error e = OK;

    (void)d;
    lock(&network_lock);
    if (c->kind != KIND_TCP) {
        e = ERROR_BAD_REQUEST;
    } else if (c->failed) {
        e = ERROR_NETWORK_CONNECTION_LOST;
    } else if (!c->ended) {
        c->ended = true;
        /* While connecting, shutdown() would give up the connection: the thread does it. */
        if (!c->connecting && shutdown(c->fd, SHUT_WR) != 0)
            e = tcp_error(c, errno);
    }
    unlock(&network_lock);
    return e;
}

/* ---- The calls: all kinds ---- */

static Error close_call(Device *d, NetworkConnection *c)
{
    (void)d;
    lock(&network_lock);
    network_drop(c);
    unlock(&network_lock);
    return OK;
}

static Error local_address(Device *d, NetworkConnection *c, NetworkAddress *out)
{
    struct sockaddr_in address = { 0 };
    socklen_t size = sizeof address;
    Error e = OK;

    (void)d;
    lock(&network_lock);
    if (c->fd < 0) {
        e = ERROR_NETWORK_CONNECTION_LOST;
    } else if (getsockname(c->fd, (struct sockaddr *)&address, &size) != 0) {
        e = network_error(errno, "getsockname", 0);
    } else {
        *out = from_linux(&address);
        if (c->asked_port)
            out->port = c->asked_port;
    }
    unlock(&network_lock);
    return e;
}

static bool linux_option(NetworkOption option, int *level, int *name)
{
    switch (option) {
    case NETWORK_KEEPALIVE:
        *level = SOL_SOCKET;
        *name = SO_KEEPALIVE;
        return true;
    case NETWORK_NO_DELAY:
        *level = IPPROTO_TCP;
        *name = TCP_NODELAY;
        return true;
    }
    return false;
}

static Error set_option(Device *d, NetworkConnection *c, NetworkOption option, int value)
{
    int level, name;
    Error e = OK;

    (void)d;
    lock(&network_lock);
    if (c->kind != KIND_TCP || !linux_option(option, &level, &name) || (value != 0 && value != 1))
        e = ERROR_BAD_REQUEST;
    else if (c->fd < 0)
        e = ERROR_NETWORK_CONNECTION_LOST;
    else if (setsockopt(c->fd, level, name, &value, sizeof value) != 0)
        e = network_error(errno, "setsockopt", 0);
    unlock(&network_lock);
    return e;
}

static Error get_option(Device *d, NetworkConnection *c, NetworkOption option, int *value)
{
    int level, name, found = 0;
    socklen_t size = sizeof found;
    Error e = OK;

    (void)d;
    lock(&network_lock);
    if (c->kind != KIND_TCP || !linux_option(option, &level, &name))
        e = ERROR_BAD_REQUEST;
    else if (c->fd < 0)
        e = ERROR_NETWORK_CONNECTION_LOST;
    else if (getsockopt(c->fd, level, name, &found, &size) != 0)
        e = network_error(errno, "getsockopt", 0);
    else
        *value = found != 0;
    unlock(&network_lock);
    return e;
}

/* ---- Ping ---- */

/* With the lock held, which keeps the thread away until the time is noted. */
static Error send_ping(NetworkConnection *c, unsigned size)
{
    /* Linux fills in the identifier and the checksum. */
    static uint8_t message[sizeof(struct icmphdr) + PING_MAX] = { ICMP_ECHO };
    ssize_t n;

    c->sent_us = time_now_us();
    do {
        n = send(c->fd, message, sizeof(struct icmphdr) + size, MSG_NOSIGNAL);
    } while (n < 0 && errno == EINTR);
    return n < 0 ? network_error(errno, "ping", 0) : OK;
}

static Error ping(Device *d, const NetworkAddress *to, unsigned size, void *owner)
{
    static bool told_not_allowed;
    const int on = 1;
    NetworkConnection *c;
    Error e = OK;

    (void)d;
    if (to->v6)
        return ERROR_NOT_SUPPORTED;
    if (size > PING_MAX)
        return ERROR_BAD_REQUEST;

    struct sockaddr_in address = to_linux(to);
    address.sin_port = 0;

    lock(&network_lock);
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_ICMP);
    if (fd < 0 && (errno == EACCES || errno == EPERM)) {
        if (!told_not_allowed)
            log_error("network", "ping is not allowed: see /proc/sys/net/ipv4/ping_group_range");
        told_not_allowed = true;
        e = ERROR_NOT_SUPPORTED;
    } else if (fd < 0) {
        e = network_error(errno, "socket", 0);
    } else if (cut_off(to)) {
        close(fd);
        e = ERROR_NETWORK_UNREACHABLE;
    } else {
        e = network_add(KIND_PING, fd, owner, &c);
    }
    if (e == OK) {
        c->outside = !is_loopback(to);
        /* IP_RECVERR: so that "unreachable" is told. */
        if (setsockopt(fd, IPPROTO_IP, IP_RECVERR, &on, sizeof on) != 0 ||
            connect(fd, (struct sockaddr *)&address, sizeof address) != 0) {
            e = network_error(errno, "ping", 0);
        } else {
            network_watch(c);
            e = send_ping(c, size);
        }
        if (e != OK)
            network_drop(c);
    }
    unlock(&network_lock);
    return e;
}

static Error cancel(Device *d, void *owner)
{
    NetworkConnection *next;

    (void)d;
    lock(&network_lock);
    network_names_cancel(owner);
    for (NetworkConnection *c = network_connections; c; c = next) {
        next = c->next;
        if (c->kind == KIND_PING && c->owner == owner)
            network_drop(c);
    }
    unlock(&network_lock);
    return OK;
}

/* ---- The driver ---- */

void network_init(unsigned offset)
{
    lock_init(&network_lock);
    port_offset = offset;
}

static const char *const kind_names[] = {
    [KIND_TCP] = "tcp", [KIND_SERVER] = "server", [KIND_UDP] = "udp", [KIND_PING] = "ping", NULL,
};

static const Value connection_values[] = {
    { "number", VALUE_UNSIGNED64, .offset = offsetof(NetworkConnection, number) },
    { "kind", VALUE_NAMED, .offset = offsetof(NetworkConnection, kind), .names = kind_names },
    { "port", VALUE_UNSIGNED16, .offset = offsetof(NetworkConnection, asked_port),
      .help = "this side's; 0: chosen by Linux" },
    { "connecting", VALUE_BOOL, .offset = offsetof(NetworkConnection, connecting) },
    { "failed", VALUE_BOOL, .offset = offsetof(NetworkConnection, failed) },
    { 0 },
};

static const Value values[] = {
    { "connections", VALUE_LIST, .where = &network_connections,
      .next = offsetof(NetworkConnection, next), .item = connection_values,
      .help = "also servers, UDP ports and pings" },
    { "name", VALUE_TEXT, .where = network_name, .help = "the computer's, which nobody is told" },
    { 0 },
};

NetworkDriver network_driver = {
    .common = { .part = { .name = "network", .lock = &network_lock, .values = values },
                .type = "network", .start = network_start, .stop = network_stop },
    .find_address = network_names_find_address,
    .find_name = network_names_find_name,
    .ping = ping,
    .cancel = cancel,
    .connect = connect_to,
    .serve = serve,
    .accept = accept_visitor,
    .open_udp = open_udp,
    .send = send_data,
    .receive = receive_data,
    .send_to = send_message,
    .receive_from = receive_message,
    .end_sending = end_sending,
    .close = close_call,
    .local_address = local_address,
    .set_option = set_option,
    .get_option = get_option,
    .interfaces = network_interfaces_list,
    .set_interface = network_interfaces_set,
    .set_name = network_interfaces_set_name,
};
