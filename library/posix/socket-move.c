/* posix.1: sending and receiving, of TCP and of local connections. What programs call is also for UDP (socket-udp.c). */
#include "sockets.h"

#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/uio.h>

#define AHEAD_MOST 16384 /* that MSG_PEEK keeps */
#define NOT_HERE (MSG_OOB | MSG_ERRQUEUE)

/* ---- What both need ---- */

/* 0, or why there is nobody on the other side. */
static int check_connected(Socket *socket)
{
    __lock(socket->lock);

    const int error = socket->closed ? EBADF : socket_take_error(socket);
    const bool has_other_side = socket->state == SOCKET_CONNECTING || socket->state == SOCKET_CONNECTED;

    __unlock(socket->lock);
    return error ? error : has_other_side ? 0 : ENOTCONN;
}

/* After an error of the kernel on its stream: a number of errno, or 0 if it was told before. */
static int error_of(Socket *socket, Error e)
{
    __lock(socket->lock);

    int error = socket->closed ? EBADF : socket_take_error(socket);

    if (!error && !socket->error_told) {
        error = e == ERROR_GONE ? ECONNRESET : error_to_errno(e);
        socket->error_told = true;
    }
    __unlock(socket->lock);
    return error;
}

/* ---- Receiving ---- */

static size_t take_ahead(Socket *socket, void *to, size_t size, bool stays)
{
    __lock(socket->lock);

    const size_t left = socket->ahead_end - socket->ahead_from, taken = size < left ? size : left;

    if (taken > 0)
        memcpy(to, socket->ahead + socket->ahead_from, taken);
    if (!stays) {
        socket->ahead_from += taken;
        if (taken == left) {
            free(socket->ahead);
            socket->ahead = NULL;
            socket->ahead_from = socket->ahead_end = 0;
        }
    }
    __unlock(socket->lock);
    return taken;
}

bool socket_has_ahead(Socket *socket)
{
    __lock(socket->lock);

    const bool has = socket->ahead_end > socket->ahead_from;

    __unlock(socket->lock);
    return has;
}

/* Reads what there is, until `size` bytes are ahead. The error of a read that gave nothing. */
static Error fill_ahead(Socket *socket, Stream *stream, size_t size)
{
    size_t got = 0;
    Error e = ERROR_NO_MEMORY;

    if (size > AHEAD_MOST)
        size = AHEAD_MOST;
    __lock(socket->lock);

    const size_t has = socket->ahead_end - socket->ahead_from;
    char *larger = has < size ? malloc(size) : NULL;

    if (has >= size) {
        e = OK;
    } else if (larger) {
        if (has > 0)
            memcpy(larger, socket->ahead + socket->ahead_from, has);
        e = res2h_stream_read(stream, larger + has, size - has, &got, 0);
        if (e == OK) {
            free(socket->ahead);
            socket->ahead = larger;
            socket->ahead_from = 0;
            socket->ahead_end = has + got;
        } else {
            free(larger);
        }
    }
    __unlock(socket->lock);
    return e;
}

/* Something for `to`, what MSG_PEEK read first. */
static Error receive_once(Socket *socket, Stream *stream, void *to, size_t size, size_t *got, bool peeks,
                          const SocketLimit *limit)
{
    size_t more = 0;

    if (peeks) {
        const Error e = fill_ahead(socket, stream, size);

        *got = take_ahead(socket, to, size, true);
        return *got > 0 ? OK : e;
    }
    *got = take_ahead(socket, to, size, false);
    if (*got == 0) /* in a thread that can be cancelled, and with a limit, the wait comes after it */
        return res2h_stream_read(stream, to, size, got,
                                 limit->has_end || cancel_at_point() || local_waits_for_accept(socket)
                                     ? 0
                                     : socket_limit_left(limit));
    if (*got < size && res2h_stream_read(stream, (char *)to + *got, size - *got, &more, 0) == OK)
        *got += more;
    return OK;
}

/* Until there is something, or the end. */
static Error wait_to_receive(Socket *socket, Stream *stream, const SocketLimit *limit)
{
    return socket->receiving_ended ? ERROR_TIME_LIMIT : socket_wait(socket, stream, WAIT_READ, limit);
}

static ssize_t failed_to_receive(Socket *socket, Error e)
{
    if (e == ERROR_STREAM_END || (socket->receiving_ended && !socket->closed))
        return 0;
    if (e == ERROR_TIME_LIMIT)
        return failed(EAGAIN);
    if (e == ERROR_INTERRUPTED || e == ERROR_CANCELLED || e == ERROR_NO_MEMORY)
        return result_of(e);

    const int error = error_of(socket, e);

    return error ? failed(error) : 0;
}

static ssize_t receive_all(Socket *socket, char *to, size_t size, size_t least, bool peeks, const SocketLimit *limit)
{
    size_t done = 0;
    Error e;

    signals_begin_wait();
    do {
        Stream *stream = socket_stream(socket);
        size_t got = 0;

        e = stream ? receive_once(socket, stream, to + done, size - done, &got, peeks, limit) : ERROR_GONE;
        done += got;
        if (e == OK && (peeks || done >= least))
            return (ssize_t)done;
        if (e == ERROR_TIME_LIMIT && !limit->tries_once)
            e = wait_to_receive(socket, stream, limit);
    } while (e == OK || socket_goes_on(e, limit));
    return done > 0 ? (ssize_t)done : failed_to_receive(socket, e);
}

/* flags: MSG_. */
static ssize_t receive(Socket *socket, void *to, size_t size, int flags, bool tries_once, Beside *beside)
{
    *beside = (Beside){ 0 };
    if (socket->type == SOCK_DGRAM)
        return udp_receive(socket, to, size, flags, tries_once, beside);
    if (flags & NOT_HERE)
        return failed(EOPNOTSUPP);

    const int error = check_connected(socket);

    if (error)
        return failed(error == ENOTCONN && socket->local ? EINVAL : error); /* as in Linux */
    if (size == 0)
        return 0;
    if (size > SSIZE_MAX)
        size = SSIZE_MAX;
    if (socket->local && *socket->local->there) { /* of a local one also a connection tells it */
        *beside = (Beside){ .has_sender = true, .is_local = true };
        strcpy(beside->local_sender, socket->local->there);
    }

    /* After shutdown there is no wait, only what had come. */
    const bool once = tries_once || flags & MSG_DONTWAIT || socket->receiving_ended;
    const SocketLimit limit = socket_limit(once, &socket->options.receive_limit);
    const size_t low = (size_t)socket->options.least;

    __atomic_add_fetch(&socket->receivers, 1, __ATOMIC_SEQ_CST);

    const ssize_t result = receive_all(socket, to, size, flags & MSG_WAITALL || low > size ? size : low,
                                       flags & MSG_PEEK, &limit);

    __atomic_sub_fetch(&socket->receivers, 1, __ATOMIC_SEQ_CST);
    return result;
}

ssize_t socket_read(DescriptorRecord *record, int flags, void *to, size_t size)
{
    Socket *socket = (Socket *)record;
    Beside beside;

    if (size == 0 && socket->type == SOCK_DGRAM) /* as in Linux: recv would take a message */
        return 0;
    return receive(socket, to, size, 0, flags & O_NONBLOCK, &beside);
}

/* ---- Sending ---- */

static ssize_t nobody_reads(int flags)
{
    if (!(flags & MSG_NOSIGNAL))
        raise(SIGPIPE);
    return failed(EPIPE);
}

static ssize_t failed_to_send(Socket *socket, Error e, int flags)
{
    if (e == ERROR_TIME_LIMIT)
        return failed(EAGAIN);
    if (e == ERROR_INTERRUPTED || e == ERROR_CANCELLED || e == ERROR_NO_MEMORY)
        return result_of(e);

    __lock(socket->lock);

    /* Of one that never was connected, why. */
    const int error = socket->closed ? EBADF : socket_take_error(socket);

    socket->error_told = true;
    __unlock(socket->lock);
    return error ? failed(error) : nobody_reads(flags);
}

/* Each piece as much as there is room for, and then it waits, as others may send meanwhile in Linux too. */
static ssize_t send_all(Socket *socket, const char *from, size_t size, int flags, const SocketLimit *limit)
{
    const bool waits_apart = limit->has_end || cancel_at_point() || local_waits_for_accept(socket);
    size_t done = 0;
    Error e;

    signals_begin_wait();
    do {
        Stream *stream = socket->sending_ended ? NULL : socket_writer(socket);
        size_t part = 0;

        e = stream ? res2h_stream_write(stream, from + done, size - done, &part,
                                        waits_apart ? 0 : socket_limit_left(limit))
                   : ERROR_GONE;
        done += part;
        if (done == size)
            return (ssize_t)done;
        if (e == ERROR_TIME_LIMIT && !limit->tries_once)
            e = socket_wait(socket, stream, WAIT_WRITE, limit);
        else if (e == OK) /* the kernel's way to say that it was interrupted after a part */
            e = ERROR_INTERRUPTED;
    } while (e == OK || socket_goes_on(e, limit));
    return done > 0 ? (ssize_t)done : failed_to_send(socket, e, flags);
}

/* address: of TCP it isn't looked at, as in Linux. */
static ssize_t send_bytes(Socket *socket, const void *from, size_t size, int flags, bool tries_once,
                          const struct sockaddr *address, socklen_t address_size)
{
    if (socket->type == SOCK_DGRAM)
        return udp_send(socket, from, size, flags, tries_once, address, address_size);
    if (flags & NOT_HERE)
        return failed(EOPNOTSUPP);

    const int error = check_connected(socket);

    if (socket->local && address && (!error || error == ENOTCONN))
        return failed(error ? EOPNOTSUPP : EISCONN);
    if (error)
        return failed(error);
    if (socket->sending_ended)
        return nobody_reads(flags);
    if (size == 0)
        return 0;

    const SocketLimit limit = socket_limit(tries_once || flags & MSG_DONTWAIT, &socket->options.send_limit);

    return send_all(socket, from, size < SSIZE_MAX ? size : SSIZE_MAX, flags, &limit);
}

ssize_t socket_write(DescriptorRecord *record, int flags, const void *from, size_t size)
{
    return send_bytes((Socket *)record, from, size, 0, flags & O_NONBLOCK, NULL, 0);
}

/* ---- What programs call ---- */

static ssize_t receive_by_number(int number, void *to, size_t size, int flags, Beside *beside)
{
    int opened;
    Socket *socket = socket_hold(number, &opened);

    if (!socket)
        return -1;

    const ssize_t result = receive(socket, to, size, flags, opened & O_NONBLOCK, beside);

    socket_release(socket);
    return result;
}

static ssize_t send_by_number(int number, const void *from, size_t size, int flags, const struct sockaddr *address,
                              socklen_t address_size)
{
    int opened;
    Socket *socket = socket_hold(number, &opened);

    if (!socket)
        return -1;

    const ssize_t result = send_bytes(socket, from, size, flags, opened & O_NONBLOCK, address, address_size);

    socket_release(socket);
    return result;
}

PUBLIC ssize_t recv(int number, void *to, size_t size, int flags)
{
    Beside beside;

    cancel_point_begin();
    return cancel_point_end(receive_by_number(number, to, size, flags, &beside));
}

/* 0, or -1 and errno. Of TCP, and of a local one without a path, the sender isn't told, as in Linux. */
static int give_sender(const Beside *beside, struct sockaddr *sender, socklen_t *size)
{
    if (beside->has_sender)
        return beside->is_local ? local_give_address(beside->local_sender, sender, size)
                                : address_give(&beside->sender, sender, size);
    *size = 0;
    return 0;
}

PUBLIC ssize_t recvfrom(int number, void *restrict to, size_t size, int flags, struct sockaddr *restrict sender,
                        socklen_t *restrict sender_size)
{
    Beside beside;

    cancel_point_begin();

    const ssize_t got = receive_by_number(number, to, size, flags, &beside);
    const bool fails = got >= 0 && sender && sender_size && give_sender(&beside, sender, sender_size) < 0;

    return cancel_point_end(fails ? -1 : got);
}

PUBLIC ssize_t sendto(int number, const void *from, size_t size, int flags, const struct sockaddr *address,
                      socklen_t address_size)
{
    cancel_point_begin();
    return cancel_point_end(send_by_number(number, from, size, flags, address, address_size));
}

PUBLIC ssize_t send(int number, const void *from, size_t size, int flags)
{
    return sendto(number, from, size, flags, NULL, 0);
}

/* As parts_size, with the error that these two have. */
static ssize_t message_size(const struct msghdr *message)
{
    return message->msg_iovlen < 0 || message->msg_iovlen > IOV_MAX ? failed(EMSGSIZE)
                                                                     : parts_size(message->msg_iov, message->msg_iovlen);
}

static ssize_t receive_message(int number, struct msghdr *message, int flags)
{
    const ssize_t total = message_size(message);

    if (total < 0)
        return -1;

    char *all = total > 0 ? malloc((size_t)total) : NULL;

    if (total > 0 && !all)
        return -1;

    Beside beside;
    const ssize_t got = receive_by_number(number, all, (size_t)total, flags, &beside);

    if (got > 0) /* with MSG_TRUNC it may be more than there is room for */
        parts_fill(message->msg_iov, all, (size_t)(got < total ? got : total));
    free(all);
    if (got < 0)
        return -1;
    message->msg_controllen = 0; /* nothing else goes beside the bytes */
    message->msg_flags = beside.flags;
    if (!message->msg_name)
        message->msg_namelen = 0;
    else if (give_sender(&beside, message->msg_name, &message->msg_namelen) < 0)
        return -1;
    return got;
}

PUBLIC ssize_t recvmsg(int number, struct msghdr *message, int flags)
{
    cancel_point_begin();
    return cancel_point_end(receive_message(number, message, flags));
}

static ssize_t send_message(int number, const struct msghdr *message, int flags)
{
    const ssize_t total = message_size(message);

    if (total < 0)
        return -1;

    char *all = total > 0 ? parts_join(message->msg_iov, message->msg_iovlen, (size_t)total) : NULL;

    if (total > 0 && !all)
        return -1;

    const ssize_t sent = send_by_number(number, all, (size_t)total, flags,
                                        message->msg_namelen > 0 ? message->msg_name : NULL, message->msg_namelen);

    free(all);
    return sent;
}

PUBLIC ssize_t sendmsg(int number, const struct msghdr *message, int flags)
{
    cancel_point_begin();
    return cancel_point_end(send_message(number, message, flags));
}
