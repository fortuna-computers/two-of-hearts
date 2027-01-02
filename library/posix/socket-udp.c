/* posix.1: sockets of UDP, each a server in /net/udp/connections, with an address to send to after connect. Receiving is
 * also that of local sockets of messages (socket-local.c). */
#include "sockets.h"

#include <arpa/inet.h>
#include <stdlib.h>
#include <string.h>

#define LARGEST 65507 /* bytes of data in one message */
#define ONE_PACKET 1472 /* most messages are no longer */
#define ANSWER_PATH_SIZE (sizeof "/net/udp/server/65535/" + NETWORK_ADDRESS_SIZE)

static bool is_same(const struct sockaddr_in *a, const struct sockaddr_in *b)
{
    return a->sin_port == b->sin_port && a->sin_addr.s_addr == b->sin_addr.s_addr;
}

/* Of the kernel, on the socket's server: a number of errno. With the lock. */
static int error_of(const Socket *socket, Error e)
{
    return socket->closed ? EBADF : e == ERROR_GONE ? ECONNRESET /* somebody has removed it */ : error_to_errno(e);
}

int udp_begin(Socket *socket)
{
    if (socket->closed)
        return failed(EBADF);
    if (socket->local)
        return local_begin_messages(socket);
    if (socket->state != SOCKET_NEW)
        return 0;
    if (socket_start_server(socket, &(struct sockaddr_in){ .sin_family = AF_INET }) < 0)
        return -1;
    socket->state = SOCKET_BOUND;
    return 0;
}

/* ---- Where it sends to ---- */

static void close_answer(Messages *messages, Answer *answer)
{
    if (!answer->stream)
        return;
    if (messages->full == answer->stream)
        messages->full = NULL;
    res2h_stream_close(answer->stream);
    answer->stream = NULL;
}

void udp_close_answers(Socket *socket)
{
    for (int i = 0; i < ANSWERS_MOST; i++)
        close_answer(&socket->messages, &socket->messages.answers[i]);
}

/* The stream to this address, which becomes the first. With the lock. */
static Error open_answer(Socket *socket, const struct sockaddr_in *to, Stream **stream)
{
    Messages *messages = &socket->messages;
    Answer *all = messages->answers;
    int at = 0;

    while (at < ANSWERS_MOST - 1 && !(all[at].stream && is_same(&all[at].to, to)))
        at++;
    if (!all[at].stream || !is_same(&all[at].to, to)) { /* none has it, and this is the one used longest ago */
        char path[ANSWER_PATH_SIZE];

        close_answer(messages, &all[at]);

        char *end = write_number(stpcpy(path, "/net/udp/server/"), ntohs(socket->here.sin_port));

        *end++ = '/';
        address_to_text(to, end);
        all[at].to = *to;

        const Error e = res2h_stream_open(path, OPEN_WRITE, &all[at].stream, 0);

        if (e != OK) {
            all[at].stream = NULL;
            return e == ERROR_FILE_NOT_FOUND ? ERROR_GONE : e; /* nobody has the port any more */
        }
    }

    const Answer first = all[at];

    memmove(all + 1, all, (size_t)at * sizeof *all);
    all[0] = first;
    *stream = first.stream;
    return OK;
}

/* ---- Sending ---- */

/* ERROR_TIME_LIMIT: there is no room, and *stream is to be waited for. */
static Error send_once(Socket *socket, const struct sockaddr_in *to, const void *from, size_t size, Stream **stream,
                       int *error)
{
    __lock(socket->lock);

    Error e = socket->closed || !socket_stream(socket) ? ERROR_GONE : open_answer(socket, to, stream);

    if (e == OK) {
        e = res2h_stream_write(*stream, size > 0 ? from : "", size, NULL, 0); /* NULL would only ask */
        if (e == ERROR_TIME_LIMIT)
            socket->messages.full = *stream;
        else if (socket->messages.full == *stream)
            socket->messages.full = NULL;
    }
    *error = e == OK ? 0 : error_of(socket, e);
    __unlock(socket->lock);
    return e;
}

static ssize_t send_message(Socket *socket, const struct sockaddr_in *to, const void *from, size_t size,
                            const SocketLimit *limit)
{
    signals_begin_wait();
    for (;;) {
        Stream *stream = NULL;
        int error;
        Error e = send_once(socket, to, from, size, &stream, &error);

        if (e == OK)
            return (ssize_t)size;
        if (e != ERROR_TIME_LIMIT)
            return failed(error == ENOMEM ? ENOBUFS : error); /* the driver's memory: later there may be room again */
        if (limit->tries_once)
            return failed(EAGAIN);
        e = wait_for_stream(own_thread(), stream, WAIT_WRITE, socket_limit_left(limit));
        /* ERROR_GONE: another thread sent to others meanwhile, or closed the socket. */
        if (e != OK && e != ERROR_GONE && !socket_goes_on(e, limit))
            return e == ERROR_TIME_LIMIT ? failed(EAGAIN) : result_of(e);
    }
}

/* Gives the socket a port, and finds where to send. 0, or -1 and errno. */
static int begin_send(Socket *socket, const struct sockaddr *address, socklen_t address_size, struct sockaddr_in *to)
{
    if (address && address_take(address, address_size, to) < 0)
        return -1;
    __lock(socket->lock);

    int result = 0;

    if (!address) {
        *to = socket->there;
        if (socket->state != SOCKET_CONNECTED)
            result = failed(socket->closed ? EBADF : EDESTADDRREQ);
    }
    if (result == 0)
        result = to->sin_port == 0 ? failed(EINVAL) : socket->sending_ended ? failed(EPIPE) : udp_begin(socket);
    __unlock(socket->lock);
    *to = socket_destination(to);
    return result;
}

ssize_t udp_send(Socket *socket, const void *from, size_t size, int flags, bool tries_once,
                 const struct sockaddr *address, socklen_t address_size)
{
    struct sockaddr_in to;

    if (flags & MSG_OOB)
        return failed(EOPNOTSUPP);
    if (socket->local)
        return local_send_message(socket, from, size, tries_once || flags & MSG_DONTWAIT, address, address_size);
    if (size > LARGEST)
        return failed(EMSGSIZE);
    if (begin_send(socket, address, address_size, &to) < 0)
        return -1;

    const SocketLimit limit = socket_limit(tries_once || flags & MSG_DONTWAIT, &socket->options.send_limit);

    return send_message(socket, &to, from, size, &limit);
}

/* ---- Receiving ---- */

void udp_forget_message(Socket *socket)
{
    free(socket->messages.message);
    socket->messages.message = NULL;
    socket->messages.has_message = false;
}

/* After connect only what comes from there counts. */
static bool is_wanted(const Socket *socket, const struct sockaddr_in *sender)
{
    return socket->local || socket->state != SOCKET_CONNECTED || is_same(sender, &socket->there);
}

/* Reads the next one, in memory of malloc. */
static Error read_message(Stream *stream, char **message, size_t *size, struct sockaddr_in *sender)
{
    char packet[ONE_PACKET], text[SENDER_SIZE];
    Error e = res2h_stream_read_from(stream, packet, sizeof packet, size, text, sizeof text, 0);

    *message = NULL;
    if (e == OK) {
        *message = malloc(*size ? *size : 1);
        if (!*message)
            return ERROR_NO_MEMORY;
        memcpy(*message, packet, *size);
    }
    while (e == ERROR_STREAM_MESSAGE_TOO_LONG) { /* again: another program may take it, and the next is longer */
        free(*message);
        *message = malloc(*size);
        if (!*message)
            return ERROR_NO_MEMORY;
        e = res2h_stream_read_from(stream, *message, *size, size, text, sizeof text, 0);
    }
    if (e == OK) {
        address_from_text(text, sender);
    } else {
        free(*message);
        *message = NULL;
    }
    return e;
}

/* Until there is one for this socket, which stays in `messages`. Never waits. With the lock. */
static Error look_for_message(Socket *socket)
{
    Messages *messages = &socket->messages;
    Stream *stream = socket_stream(socket);

    while (!messages->has_message) {
        const Error e = socket->closed || !stream ? ERROR_GONE
                                                  : read_message(stream, &messages->message, &messages->size,
                                                                 &messages->sender);

        if (e != OK)
            return e;
        messages->has_message = true;
        if (socket->local)
            local_split_message(socket, messages->message, &messages->size);
        if (!is_wanted(socket, &messages->sender))
            udp_forget_message(socket);
    }
    return OK;
}

bool udp_has_message(Socket *socket)
{
    __lock(socket->lock);

    const bool has = look_for_message(socket) == OK;

    __unlock(socket->lock);
    return has;
}

/* What fits. Gives how much that is, or with MSG_TRUNC how long the message was. With the lock. */
static ssize_t take_message(Socket *socket, void *to, size_t size, int flags, Beside *beside)
{
    const Messages *messages = &socket->messages;
    const size_t whole = messages->size, taken = size < whole ? size : whole;

    if (taken > 0)
        memcpy(to, messages->message, taken);
    *beside = (Beside){ .has_sender = true, .sender = messages->sender, .flags = taken < whole ? MSG_TRUNC : 0 };
    if (socket->local) {
        beside->is_local = true;
        beside->has_sender = *socket->local->sender;
        strcpy(beside->local_sender, socket->local->sender);
    }
    if (!(flags & MSG_PEEK))
        udp_forget_message(socket);
    return (ssize_t)(flags & MSG_TRUNC ? whole : taken);
}

static ssize_t receive_message(Socket *socket, void *to, size_t size, int flags, Beside *beside,
                               const SocketLimit *limit)
{
    signals_begin_wait();
    for (;;) {
        ssize_t result = -1;

        __lock(socket->lock);

        Stream *stream = socket_stream(socket);
        const bool is_over = socket->receiving_ended && !socket->closed;
        Error e = look_for_message(socket);
        const int error = error_of(socket, e);

        if (e == OK)
            result = take_message(socket, to, size, flags, beside);
        __unlock(socket->lock);
        if (e == OK)
            return result;
        if (e == ERROR_TIME_LIMIT && limit->tries_once)
            return failed(EAGAIN);
        if (is_over) /* by shutdown */
            return 0;
        if (e != ERROR_TIME_LIMIT)
            return failed(error);
        e = wait_for_stream(own_thread(), stream, WAIT_READ, socket_limit_left(limit));
        if (e != OK && e != ERROR_GONE && !socket_goes_on(e, limit))
            return e == ERROR_TIME_LIMIT ? failed(EAGAIN) : result_of(e);
    }
}

ssize_t udp_receive(Socket *socket, void *to, size_t size, int flags, bool tries_once, Beside *beside)
{
    if (flags & (MSG_OOB | MSG_ERRQUEUE))
        return failed(EOPNOTSUPP);
    __lock(socket->lock);

    const int began = udp_begin(socket);

    __unlock(socket->lock);
    if (began < 0)
        return -1;

    const SocketLimit limit = socket_limit(tries_once || flags & MSG_DONTWAIT, &socket->options.receive_limit);

    __atomic_add_fetch(&socket->receivers, 1, __ATOMIC_SEQ_CST);

    const ssize_t result = receive_message(socket, to, size, flags, beside, &limit);

    __atomic_sub_fetch(&socket->receivers, 1, __ATOMIC_SEQ_CST);
    return result;
}

/* ---- connect ---- */

int udp_connect(Socket *socket, const struct sockaddr_in *there)
{
    __lock(socket->lock);

    const int result = udp_begin(socket);

    if (result == 0) {
        socket->there = socket_destination(there);
        socket->state = SOCKET_CONNECTED;
        if (socket->messages.has_message && !is_wanted(socket, &socket->messages.sender))
            udp_forget_message(socket);
    }
    __unlock(socket->lock);
    return result;
}

void udp_disconnect(Socket *socket)
{
    __lock(socket->lock);
    if (socket->state == SOCKET_CONNECTED) {
        socket->there = (struct sockaddr_in){ .sin_family = AF_INET };
        socket->state = SOCKET_BOUND;
        if (!socket->chose_port) { /* in Linux it then has none either */
            socket_drop_stream(socket);
            udp_forget_message(socket);
            socket->here = (struct sockaddr_in){ .sin_family = AF_INET };
            socket->state = SOCKET_NEW;
        }
    }
    __unlock(socket->lock);
}
