/* posix.1: servers and connections of TCP, each an entry in /net/tcp/connections. bind, connect and shutdown are also
 * those of UDP, whose own part is in socket-udp.c. */
#include "sockets.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <string.h>

/* Of making an entry. */
static int entry_errno(Error e)
{
    return e == ERROR_NO_MEMORY     ? ENOBUFS /* also when there are 32 in the computer */
           : e == ERROR_BAD_REQUEST ? EADDRNOTAVAIL
                                    : error_to_errno(e);
}

/* ---- Servers ---- */

/* Of TCP the kernel takes visitors from now on, before listen. */
int socket_start_server(Socket *socket, const struct sockaddr_in *here)
{
    char from[NETWORK_ADDRESS_SIZE];

    address_to_text(here, from);

    const Error e = socket_create_entry(socket, &(NetworkEntry){ .from = from }, OPEN_READ);

    if (e != OK)
        return failed(entry_errno(e));
    socket->here = *here;
    if (here->sin_port == 0 && !socket_read_here(socket)) {
        socket_drop_stream(socket);
        return failed(ENOBUFS);
    }
    return 0;
}

PUBLIC int bind(int number, const struct sockaddr *address, socklen_t size)
{
    Socket *socket = socket_hold(number, NULL);
    struct sockaddr_in here;

    if (!socket)
        return -1;
    if (socket->local) {
        const int bound = local_bind(socket, address, size);

        socket_release(socket);
        return bound;
    }

    int result = address_take(address, size, &here);

    if (result == 0) {
        here = (struct sockaddr_in){ .sin_family = AF_INET, .sin_port = here.sin_port, .sin_addr = here.sin_addr };
        __lock(socket->lock);
        result = socket->closed                                               ? failed(EBADF)
                 : socket->state != SOCKET_NEW || socket->here.sin_port != 0 ? failed(EINVAL)
                                                                             : socket_start_server(socket, &here);
        if (result == 0) {
            socket->state = SOCKET_BOUND;
            socket->chose_port = true;
        }
        __unlock(socket->lock);
    }
    socket_release(socket);
    return result;
}

/* With the lock. */
static int start_listening(Socket *socket)
{
    if (socket->closed)
        return failed(EBADF);
    if (socket->type == SOCK_DGRAM)
        return failed(EOPNOTSUPP);
    if (socket->state == SOCKET_CONNECTING || socket->state == SOCKET_CONNECTED)
        return failed(EINVAL);
    if (socket->local && socket->state == SOCKET_NEW) /* it needs a path */
        return failed(EINVAL);
    if (socket->state == SOCKET_NEW && socket_start_server(socket, &(struct sockaddr_in){ .sin_family = AF_INET,
                                                            .sin_port = socket->here.sin_port,
                                                            .sin_addr = socket->here.sin_addr }) < 0)
        return -1;
    socket->state = SOCKET_LISTENING;
    return 0;
}

PUBLIC int listen(int number, int most)
{
    Socket *socket = socket_hold(number, NULL);

    (void)most; /* 8 for the kernel, and the others wait in the driver. Of a local one what fits in its stream */
    if (!socket)
        return -1;
    __lock(socket->lock);

    const int result = start_listening(socket);

    __unlock(socket->lock);
    socket_release(socket);
    return result;
}

/* ---- Visitors ---- */

/* NULL, and *e: ERROR_FILE_NOT_FOUND or ERROR_IN_USE if it is gone, or if another program took it. */
static Socket *open_visitor(const Socket *server, const char *folder, const char *address, Error *e)
{
    Socket *visitor = socket_make(SOCK_STREAM);
    char path[NETWORK_PATH_SIZE];

    *e = ERROR_NO_MEMORY;
    if (visitor) {
        network_entry_path(folder, "data", path);
        *e = res2h_stream_open(path, OPEN_WRITE, &visitor->record.stream, 0);
    }
    if (*e != OK) {
        if (visitor)
            descriptor_release(&visitor->record);
        if (*e != ERROR_FILE_NOT_FOUND && *e != ERROR_IN_USE)
            res2h_remove(folder); /* nobody will take it now */
        return NULL;
    }
    strcpy(visitor->folder, folder);
    address_from_text(address, &visitor->there);
    visitor->state = SOCKET_CONNECTED;
    visitor->options = server->options;
    socket_send_options(visitor);
    return visitor;
}

/* The next one. ERROR_TIME_LIMIT: none waits. ERROR_FILE_NOT_FOUND or ERROR_IN_USE: this one is gone. */
static Error take_visitor(const Socket *server, Stream *stream, Socket **visitor)
{
    char folder[NETWORK_PATH_SIZE], address[NETWORK_ADDRESS_SIZE];

    if (server->local) {
        const Error e = local_visitor(stream, visitor);

        if (e == OK) {
            (*visitor)->options = server->options;
            strcpy((*visitor)->local->here, server->local->here);
        }
        return e;
    }

    Error e = network_entry_visitor(stream, folder, address, 0);

    if (e == OK)
        *visitor = open_visitor(server, folder, address, &e);
    return e;
}

/* Why accept gives up. */
static int failed_to_accept(Socket *server, Error e, const SocketLimit *limit)
{
    __lock(server->lock);

    const bool closed = server->closed, listens = server->state == SOCKET_LISTENING;

    __unlock(server->lock);
    if (closed)
        return failed(EBADF);
    if (!listens) /* ended by shutdown in another thread */
        return failed(EINVAL);
    if (e == ERROR_TIME_LIMIT && (limit->tries_once || limit->has_end))
        return failed(EAGAIN);
    return failed(e == ERROR_NO_MEMORY ? ENOBUFS : error_to_errno(e));
}

static Socket *next_visitor(Socket *server, bool tries_once)
{
    const SocketLimit limit = socket_limit(tries_once, &server->options.receive_limit);
    Socket *visitor;
    PosixThread *own = own_thread();
    Error e;

    signals_begin_wait();
    for (;;) {
        Stream *stream = server->state == SOCKET_LISTENING ? socket_stream(server) : NULL;

        e = stream ? take_visitor(server, stream, &visitor) : ERROR_GONE;
        if (e == OK)
            return visitor;
        if (e == ERROR_FILE_NOT_FOUND || e == ERROR_IN_USE)
            continue;
        if (e == ERROR_TIME_LIMIT && !tries_once) {
            e = wait_for_stream(own, stream, WAIT_READ, socket_limit_left(&limit));
            if (e == OK || socket_goes_on(e, &limit))
                continue;
        }
        failed_to_accept(server, e, &limit);
        return NULL;
    }
}

static int accept_visitor(int number, struct sockaddr *restrict address, socklen_t *restrict size, int flags)
{
    int server_flags;

    if (flags & ~(SOCK_NONBLOCK | SOCK_CLOEXEC))
        return failed(EINVAL);

    Socket *server = socket_hold(number, &server_flags);

    if (!server)
        return -1;
    if (server->type == SOCK_DGRAM) {
        socket_release(server);
        return failed(EOPNOTSUPP);
    }

    Socket *visitor = next_visitor(server, server_flags & O_NONBLOCK);
    struct sockaddr_in there;
    char local_there[LOCAL_PATH_SIZE];
    const bool is_local = server->local;
    int result = -1;

    if (visitor) {
        if (is_local)
            strcpy(local_there, visitor->local->there);
        there = visitor->there; /* another thread may close it as soon as it has a number */
        result = socket_give_number(visitor, flags);
    }
    socket_release(server);
    if (result >= 0 && address &&
        (is_local ? local_give_address(local_there, address, size) : address_give(&there, address, size)) < 0) {
        descriptor_close(result);
        return failed(EINVAL);
    }
    return result;
}

PUBLIC int accept4(int number, struct sockaddr *restrict address, socklen_t *restrict size, int flags)
{
    cancel_point_begin();
    return (int)cancel_point_end(accept_visitor(number, address, size, flags));
}

PUBLIC int accept(int number, struct sockaddr *restrict address, socklen_t *restrict size)
{
    return accept4(number, address, size, 0);
}

/* ---- Connecting ---- */

/* It can be tried again, from the same address if it was bound. With the lock. */
static void forget_connection(Socket *socket)
{
    socket_drop_stream(socket);
    socket->state = SOCKET_NEW;
    socket->connect_unfinished = false;
}

void socket_look(Socket *socket)
{
    Stream *stream = socket_stream(socket);

    if (socket->state != SOCKET_CONNECTING || !stream)
        return;

    /* It sends nothing, and the kernel says how it is. ERROR_BAD_REQUEST: open, and the sending was ended. */
    const Error e = res2h_stream_write(stream, "", 0, NULL, 0);

    if (e == ERROR_TIME_LIMIT)
        return;
    if (e == OK || e == ERROR_BAD_REQUEST) {
        socket->state = SOCKET_CONNECTED;
        return;
    }
    forget_connection(socket);
    socket->error = e == ERROR_GONE ? ECONNABORTED : error_to_errno(e); /* somebody has removed it */
}

int socket_take_error(Socket *socket)
{
    socket_look(socket);

    const int error = socket->error;

    socket->error = 0;
    return error;
}

struct sockaddr_in socket_destination(const struct sockaddr_in *given)
{
    struct sockaddr_in there = { .sin_family = AF_INET, .sin_port = given->sin_port, .sin_addr = given->sin_addr };

    if (there.sin_addr.s_addr == htonl(INADDR_ANY))
        there.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return there;
}

/* With the lock. */
static int start_connection(Socket *socket, const struct sockaddr_in *given)
{
    char from[NETWORK_ADDRESS_SIZE], to[NETWORK_ADDRESS_SIZE];
    const struct sockaddr_in there = socket_destination(given);
    const bool is_bound = socket->here.sin_port != 0;

    if (there.sin_port == 0) /* nobody can be there, and the kernel doesn't take it */
        return failed(ECONNREFUSED);
    address_to_text(&there, to);
    if (is_bound)
        address_to_text(&socket->here, from);

    const Error e = socket_create_entry(socket, &(NetworkEntry){ .to = to, .from = is_bound ? from : NULL }, OPEN_WRITE);

    if (e != OK) {
        forget_connection(socket);
        return failed(entry_errno(e));
    }
    socket->there = there;
    socket->state = SOCKET_CONNECTING;
    socket->error_told = socket->receiving_ended = socket->sending_ended = false;
    socket_send_options(socket);
    return 0;
}

/* 1: it goes on connecting. 0: connected. -1, and errno. With the lock. */
static int begin_connect(Socket *socket, const struct sockaddr_in *there)
{
    if (socket->closed)
        return failed(EBADF);

    const int error = socket_take_error(socket);

    if (error)
        return failed(error);
    switch (socket->state) {
    case SOCKET_NEW:
    case SOCKET_BOUND: return start_connection(socket, there) < 0 ? -1 : 1;
    case SOCKET_CONNECTING: return 1;
    case SOCKET_CONNECTED:
        if (!socket->connect_unfinished)
            break;
        socket->connect_unfinished = false;
        return 0;
    case SOCKET_LISTENING: break;
    }
    return failed(EISCONN);
}

/* 0, or -1 and errno; EINPROGRESS: not yet. */
static int wait_connected(Socket *socket, const SocketLimit *limit)
{
    PosixThread *own = own_thread();

    signals_begin_wait();
    for (;;) {
        __lock(socket->lock);

        Stream *stream = socket_stream(socket);
        const int told = socket->closed ? EBADF : socket_take_error(socket);
        const int error = told || stream ? told : ECONNABORTED; /* another thread undid it */
        const bool is_connected = socket->state == SOCKET_CONNECTED;

        if (error || is_connected)
            socket->connect_unfinished = false;
        __unlock(socket->lock);
        if (error)
            return failed(error);
        if (is_connected)
            return 0;

        const Error e = wait_for_stream(own, stream, WAIT_WRITE, socket_limit_left(limit));

        if (e == ERROR_TIME_LIMIT)
            return failed(EINPROGRESS);
        if (e != OK && e != ERROR_GONE && !socket_goes_on(e, limit))
            return failed(error_to_errno(e));
    }
}

/* AF_UNSPEC: back to how it was before any connect. */
static int disconnect(Socket *socket)
{
    __lock(socket->lock);
    if (socket->state == SOCKET_CONNECTING || socket->state == SOCKET_CONNECTED) {
        forget_connection(socket);
        socket->here = (struct sockaddr_in){ .sin_family = AF_INET };
    }
    __unlock(socket->lock);
    return 0;
}

static int connect_socket(Socket *socket, const struct sockaddr *address, socklen_t size, bool tries_once)
{
    struct sockaddr_in there;

    if (socket->local)
        return local_connect(socket, address, size, tries_once);
    if (size >= sizeof address->sa_family && address->sa_family == AF_UNSPEC) {
        if (socket->type != SOCK_DGRAM)
            return disconnect(socket);
        udp_disconnect(socket);
        return 0;
    }
    if (address_take(address, size, &there) < 0)
        return -1;
    if (socket->type == SOCK_DGRAM)
        return udp_connect(socket, &there);
    __lock(socket->lock);

    const bool is_first = !socket->connect_unfinished;
    const int began = begin_connect(socket, &there);

    if (began == 1)
        socket->connect_unfinished = true;
    __unlock(socket->lock);
    if (began != 1)
        return began;
    if (tries_once)
        return failed(is_first ? EINPROGRESS : EALREADY);

    const SocketLimit limit = socket_limit(false, &socket->options.send_limit);

    return wait_connected(socket, &limit);
}

PUBLIC int connect(int number, const struct sockaddr *address, socklen_t size)
{
    int flags;

    cancel_point_begin();

    Socket *socket = socket_hold(number, &flags);
    const int result = socket ? connect_socket(socket, address, size, flags & O_NONBLOCK) : -1;

    if (socket)
        socket_release(socket);
    return (int)cancel_point_end(result);
}

/* ---- Ending ---- */

/* With the lock. */
static int end_connection(Socket *socket, bool receiving, bool sending)
{
    Error e = OK;

    if (sending && !socket->sending_ended) {
        if (socket->local && socket->type == SOCK_STREAM) { /* the other side then reads the end */
            Stream *writer = __atomic_exchange_n(&socket->local->writer, NULL, __ATOMIC_ACQ_REL);

            if (writer)
                res2h_stream_close(writer);
        } else if (socket->type == SOCK_STREAM) /* of UDP nobody is told */
            e = socket_change(socket, "sending", false);
        if (e == ERROR_GONE || e == ERROR_FILE_NOT_FOUND) /* somebody has removed it */
            return failed(ENOTCONN);
        socket->sending_ended = e == OK;
    }
    if (receiving)
        socket->receiving_ended = true;
    /* The kernel can't wake who waits to receive, unless the stream closes. Nothing is lost: who waits has read all. */
    if (e == OK && receiving && socket->sending_ended && __atomic_load_n(&socket->receivers, __ATOMIC_SEQ_CST) > 0) {
        if (!socket->local)
            socket_read_here(socket);
        socket_drop_stream(socket);
    }
    return result_of(e);
}

PUBLIC int shutdown(int number, int how)
{
    Socket *socket = socket_hold(number, NULL);
    int result = 0;

    if (!socket)
        return -1;
    __lock(socket->lock);
    if (how != SHUT_RD && how != SHUT_WR && how != SHUT_RDWR) {
        result = failed(EINVAL);
    } else if (socket->state == SOCKET_LISTENING) { /* who waits in accept gets EINVAL */
        if (how != SHUT_WR) {
            socket->state = SOCKET_NEW;
            socket_drop_stream(socket);
        }
    } else if (socket->state == SOCKET_CONNECTED || socket->state == SOCKET_CONNECTING) {
        result = end_connection(socket, how != SHUT_WR, how != SHUT_RD);
    } else if (socket->local) { /* as in Linux */
        socket->receiving_ended |= how != SHUT_WR;
        socket->sending_ended |= how != SHUT_RD;
    } else {
        result = failed(ENOTCONN);
    }
    __unlock(socket->lock);
    socket_release(socket);
    return result;
}
