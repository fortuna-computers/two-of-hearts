/* posix.1: the options of sockets. The kernel has two of them; the library does four, and keeps the others. */
#include "sockets.h"

#include <limits.h>
#include <netinet/tcp.h>
#include <stddef.h>
#include <string.h>

/* ---- What they are ---- */

typedef enum {
    IS_FLAG,   /* an int, given back as 0 or 1 */
    IS_NUMBER, /* an int */
    IS_LEAST,  /* an int, where 0 counts as 1 */
    IS_LIMIT,  /* struct timeval */
    IS_LINGER,
    IS_KERNEL_FLAG, /* a bool of SocketOptions, and `key` in `settings` */
} OptionKind;

typedef struct {
    int level, name;
    OptionKind kind;
    size_t offset; /* in SocketOptions */
    const char *key;
} Option;

#define KEPT(place) offsetof(SocketOptions, kept[place])

enum { RECEIVE_MEMORY = 5, SEND_MEMORY = 6, SEND_LEAST = 7 };

static const Option all_options[] = {
    { SOL_SOCKET, SO_KEEPALIVE, IS_KERNEL_FLAG, offsetof(SocketOptions, keepalive), "keepalive" },
    { IPPROTO_TCP, TCP_NODELAY, IS_KERNEL_FLAG, offsetof(SocketOptions, no_delay), "no_delay" },
    { SOL_SOCKET, SO_RCVTIMEO, IS_LIMIT, offsetof(SocketOptions, receive_limit), NULL },
    { SOL_SOCKET, SO_SNDTIMEO, IS_LIMIT, offsetof(SocketOptions, send_limit), NULL },
    { SOL_SOCKET, SO_RCVLOWAT, IS_LEAST, offsetof(SocketOptions, least), NULL },
    { SOL_SOCKET, SO_LINGER, IS_LINGER, offsetof(SocketOptions, linger), NULL },
    { SOL_SOCKET, SO_REUSEADDR, IS_FLAG, KEPT(0), NULL },
    { SOL_SOCKET, SO_BROADCAST, IS_FLAG, KEPT(1), NULL },
    { SOL_SOCKET, SO_DEBUG, IS_FLAG, KEPT(2), NULL },
    { SOL_SOCKET, SO_DONTROUTE, IS_FLAG, KEPT(3), NULL },
    { SOL_SOCKET, SO_OOBINLINE, IS_FLAG, KEPT(4), NULL },
    { SOL_SOCKET, SO_RCVBUF, IS_NUMBER, KEPT(RECEIVE_MEMORY), NULL },
    { SOL_SOCKET, SO_SNDBUF, IS_NUMBER, KEPT(SEND_MEMORY), NULL },
    { SOL_SOCKET, SO_SNDLOWAT, IS_NUMBER, KEPT(SEND_LEAST), NULL },
};

const SocketOptions socket_options_at_first = {
    .least = 1,
    .kept = { [RECEIVE_MEMORY] = 16384, [SEND_MEMORY] = 16384, [SEND_LEAST] = 1 },
};

static const Option *find_option(int type, int level, int name)
{
    if (type == SOCK_DGRAM && level == IPPROTO_TCP)
        return NULL;
    for (size_t i = 0; i < sizeof all_options / sizeof all_options[0]; i++)
        if (all_options[i].level == level && all_options[i].name == name)
            return &all_options[i];
    return NULL;
}

/* ---- The kernel's ---- */

Error socket_change(const Socket *socket, const char *key, bool value)
{
    Database *settings;
    Error e = socket_open_settings(socket->folder, OPEN_WRITE, &settings);

    if (e != OK)
        return e;
    e = res2h_db_set_bool(settings, key, value);
    if (e != OK)
        res2h_db_undo(settings);

    const Error closed = res2h_db_close(settings);

    return e == OK ? closed : e;
}

/* One that fails is no reason to lose the connection: it is over, or its driver has stopped. */
void socket_send_options(Socket *socket)
{
    for (size_t i = 0; i < sizeof all_options / sizeof all_options[0]; i++) {
        const Option *option = &all_options[i];

        if (option->key && *(const bool *)((const char *)&socket->options + option->offset))
            socket_change(socket, option->key, true);
    }
}

/* ---- Setting ---- */

static size_t size_of(OptionKind kind)
{
    return kind == IS_LIMIT ? sizeof(struct timeval) : kind == IS_LINGER ? sizeof(struct linger) : sizeof(int);
}

/* With the lock. */
static int set_option(Socket *socket, const Option *option, const void *from)
{
    void *to = (char *)&socket->options + option->offset;
    int number = 0;

    if (option->kind == IS_LIMIT) {
        struct timeval limit;

        memcpy(&limit, from, sizeof limit);
        if (limit.tv_usec < 0 || limit.tv_usec >= 1000000)
            return failed(EDOM);
        if (limit.tv_sec < 0) /* over at once */
            limit = (struct timeval){ .tv_usec = 1 };
        memcpy(to, &limit, sizeof limit);
        return 0;
    }
    if (option->kind == IS_LINGER) {
        memcpy(to, from, sizeof(struct linger));
        return 0;
    }
    memcpy(&number, from, sizeof number);
    if (option->kind == IS_KERNEL_FLAG) {
        const bool value = number != 0, has_entry = socket->type == SOCK_STREAM && !socket->local &&
                                                    socket->state >= SOCKET_CONNECTING && socket_stream(socket);

        if (*(bool *)to != value && has_entry)
            socket_change(socket, option->key, value); /* as in socket_send_options */
        *(bool *)to = value;
        return 0;
    }
    if (option->kind == IS_FLAG)
        number = number != 0;
    else if (option->kind == IS_LEAST && number <= 0)
        number = number < 0 ? INT_MAX : 1; /* as in Linux */
    memcpy(to, &number, sizeof number);
    return 0;
}

PUBLIC int setsockopt(int number, int level, int name, const void *from, socklen_t size)
{
    Socket *socket = socket_hold(number, NULL);
    int result;

    if (!socket)
        return -1;

    const Option *option = find_option(socket->type, level, name);

    if (socket->local && level != SOL_SOCKET) {
        result = failed(EOPNOTSUPP);
    } else if (!option) {
        result = failed(ENOPROTOOPT);
    } else if (size > INT_MAX || size < size_of(option->kind)) {
        result = failed(EINVAL);
    } else {
        __lock(socket->lock);
        result = set_option(socket, option, from);
        __unlock(socket->lock);
    }
    socket_release(socket);
    return result;
}

/* ---- Getting ---- */

/* Why the connection failed or was lost, once. With the lock. */
static int take_error(Socket *socket)
{
    Stream *stream = socket_stream(socket);

    const int error = socket_take_error(socket);

    if (error)
        return error;
    if (socket->type == SOCK_DGRAM || socket->local) /* each call has told its own */
        return 0;
    if (socket->state != SOCKET_CONNECTED || !stream || socket->error_told)
        return 0;

    const Error e = res2h_stream_write(stream, "", 0, NULL, 0); /* as in socket_look */

    if (e == OK || e == ERROR_TIME_LIMIT || e == ERROR_BAD_REQUEST)
        return 0;
    socket->error_told = true;
    return e == ERROR_GONE ? ECONNRESET : error_to_errno(e);
}

/* What only can be read. false: there is no such option. With the lock. */
static bool get_fact(Socket *socket, int level, int name, int *value)
{
    if (level != SOL_SOCKET)
        return false;
    switch (name) {
    case SO_ERROR: *value = take_error(socket); return true;
    case SO_TYPE: *value = socket->type; return true;
    case SO_ACCEPTCONN: *value = socket->state == SOCKET_LISTENING; return true;
    default: return false;
    }
}

PUBLIC int getsockopt(int number, int level, int name, void *restrict to, socklen_t *restrict size)
{
    union {
        int number;
        struct timeval limit;
        struct linger linger;
        struct ucred program;
    } value = { 0 };
    size_t has = sizeof(int);
    int error = 0;
    Socket *socket = socket_hold(number, NULL);

    if (!socket)
        return -1;

    const Option *option = find_option(socket->type, level, name);

    __lock(socket->lock);
    if (*size > INT_MAX) {
        error = EINVAL;
    } else if (socket->local && level != SOL_SOCKET) {
        error = EOPNOTSUPP;
    } else if (socket->local && name == SO_PEERCRED) {
        has = sizeof value.program;
        value.program = socket->state == SOCKET_CONNECTED
                            ? (struct ucred){ .pid = socket->local->program, .uid = OWNER, .gid = OWNER }
                            : (struct ucred){ .pid = 0, .uid = (uid_t)-1, .gid = (gid_t)-1 }; /* as in Linux */
    } else if (option) {
        const void *from = (const char *)&socket->options + option->offset;

        has = size_of(option->kind);
        if (option->kind == IS_KERNEL_FLAG)
            value.number = *(const bool *)from;
        else
            memcpy(&value, from, has);
    } else if (!get_fact(socket, level, name, &value.number)) {
        error = ENOPROTOOPT;
    }
    __unlock(socket->lock);
    socket_release(socket);
    if (error)
        return failed(error);
    if (*size > has)
        *size = (socklen_t)has;
    memcpy(to, &value, *size);
    return 0;
}

/* Bytes that overtake the others (MSG_OOB) aren't there. */
PUBLIC int sockatmark(int number)
{
    Socket *socket = socket_hold(number, NULL);

    if (!socket)
        return errno == ENOTSOCK ? failed(ENOTTY) : -1;
    socket_release(socket);
    return 0;
}
