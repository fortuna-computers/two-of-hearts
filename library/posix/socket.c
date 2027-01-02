/* posix.1: sockets: the record of each, and how it waits. TCP itself is in socket-tcp.c. */
#include "sockets.h"

#include <fcntl.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(SOCK_NONBLOCK == O_NONBLOCK && SOCK_CLOEXEC == O_CLOEXEC, "flags of socket() go to the descriptor");

/* ---- The record ---- */

static void close_socket(DescriptorRecord *record)
{
    Socket *socket = (Socket *)record;

    __lock(socket->lock);
    socket->closed = true;
    socket_drop_stream(socket);
    __unlock(socket->lock);
}

static void free_socket(DescriptorRecord *record)
{
    Socket *socket = (Socket *)record;

    free(socket->ahead);
    udp_forget_message(socket);
    free(socket->local);
    free(socket);
}

static const DescriptorActions actions = {
    .read = socket_read,
    .write = socket_write,
    .close = close_socket,
    .free = free_socket,
};

Socket *socket_make(int type)
{
    Socket *socket = calloc(1, sizeof *socket);

    if (!socket)
        return NULL;
    socket->record = (DescriptorRecord){ .actions = &actions, .users = 1 };
    socket->type = type;
    socket->here.sin_family = socket->there.sin_family = AF_INET;
    socket->options = socket_options_at_first;
    return socket;
}

int socket_give_number(Socket *socket, int flags)
{
    const int number = descriptor_add_record(&socket->record, flags), error = errno;

    if (number < 0) {
        close_socket(&socket->record);
        free_socket(&socket->record);
        errno = error;
    }
    return number;
}

Socket *socket_hold(int number, int *flags)
{
    return (Socket *)descriptor_hold(number, flags); /* only sockets have a record */
}

void socket_release(Socket *socket)
{
    const int error = errno;

    descriptor_release(&socket->record);
    errno = error;
}

Stream *socket_stream(const Socket *socket)
{
    return __atomic_load_n(&socket->record.stream, __ATOMIC_ACQUIRE);
}

Stream *socket_writer(Socket *socket)
{
    return socket->local ? __atomic_load_n(&socket->local->writer, __ATOMIC_ACQUIRE) : socket_stream(socket);
}

void socket_drop_stream(Socket *socket)
{
    if (socket->local)
        local_drop(socket);

    Stream *old = __atomic_exchange_n(&socket->record.stream, NULL, __ATOMIC_ACQ_REL);

    udp_close_answers(socket);
    if (old)
        res2h_stream_close(old);
}

Error socket_create_entry(Socket *socket, const NetworkEntry *wanted, unsigned how)
{
    Stream *stream;

    socket_drop_stream(socket);

    const Error e = network_entry_create(socket->type == SOCK_DGRAM ? UDP : TCP, wanted, how, socket->folder, &stream);

    __atomic_store_n(&socket->record.stream, stream, __ATOMIC_RELEASE); /* NULL after an error */
    return e;
}

PUBLIC int socket(int domain, int type, int protocol)
{
    const int flags = type & (SOCK_NONBLOCK | SOCK_CLOEXEC);

    type &= ~flags;
    if (domain != AF_INET && domain != AF_UNIX)
        return failed(EAFNOSUPPORT);
    if (type < SOCK_STREAM || type > SOCK_PACKET)
        return failed(EINVAL);

    const int only = domain == AF_UNIX ? PF_UNIX : type == SOCK_STREAM ? IPPROTO_TCP : IPPROTO_UDP;

    if ((type != SOCK_STREAM && type != SOCK_DGRAM) || (protocol != 0 && protocol != only))
        return failed(EPROTONOSUPPORT);

    Socket *socket = socket_make(type);

    if (socket && domain == AF_UNIX && !local_make(socket)) {
        socket_release(socket);
        return -1;
    }
    return socket ? socket_give_number(socket, flags) : -1;
}

/* ---- From the parent ---- */

/* SOCK_STREAM or SOCK_DGRAM; 0: it isn't one. */
static int type_of_path(const char *path, char folder[NETWORK_PATH_SIZE])
{
    return network_entry_folder(TCP, path, folder) ? SOCK_STREAM : network_entry_folder(UDP, path, folder) ? SOCK_DGRAM : 0;
}

bool is_socket_path(const char *path)
{
    char folder[NETWORK_PATH_SIZE];

    return !*path || local_kind(path) || type_of_path(path, folder) != 0; /* "": a socket without a stream */
}

/* What is known only by `settings`. Of UDP only a server becomes a socket, and its address of connect isn't known. */
static void fill_from_settings(Socket *socket)
{
    char text[NETWORK_ADDRESS_SIZE];
    Database *settings;
    bool sending = true;

    socket->state = SOCKET_CONNECTED;
    if (socket_open_settings(socket->folder, OPEN_READ, &settings) != OK)
        return; /* somebody has removed it, so it is over */
    if (res2h_db_get_text(settings, "state", text, sizeof text, NULL) == OK)
        socket->state = strcmp(text, "serving") == 0      ? (socket->type == SOCK_DGRAM ? SOCKET_BOUND : SOCKET_LISTENING)
                        : strcmp(text, "connecting") == 0 ? SOCKET_CONNECTING
                                                          : SOCKET_CONNECTED;
    if (res2h_db_get_text(settings, "from", text, sizeof text, NULL) == OK)
        address_from_text(text, &socket->here);
    if (res2h_db_get_text(settings, "address", text, sizeof text, NULL) == OK)
        address_from_text(text, &socket->there);
    if (res2h_db_get_bool(settings, "sending", &sending) == OK)
        socket->sending_ended = !sending;
    /* A server has neither, and then they stay as they are. */
    res2h_db_get_bool(settings, "keepalive", &socket->options.keepalive);
    res2h_db_get_bool(settings, "no_delay", &socket->options.no_delay);
    res2h_db_close(settings);
}

bool socket_of_stream(int number, Stream *stream, DescriptorRecord **record)
{
    char path[LOCAL_NAME_SIZE], folder[NETWORK_PATH_SIZE];
    Res2hInfo info = { .path = path, .path_size = sizeof path };

    *record = NULL;
    /* A path that doesn't fit is an error, and none of these. */
    if (res2h_info(HANDLE(stream), &info) != OK)
        return true;
    if (local_kind(path)) {
        Socket *local = NULL;
        const bool has_memory = local_take_over(number, stream, path, &local);

        *record = local ? &local->record : NULL;
        return has_memory;
    }

    const int type = type_of_path(path, folder);

    if (type == 0)
        return true;

    Socket *socket = socket_make(type);

    if (!socket)
        return false;
    strcpy(socket->folder, folder);
    fill_from_settings(socket);
    if (type == SOCK_DGRAM && socket->state != SOCKET_BOUND) { /* our own programs' way to send: a plain stream */
        free_socket(&socket->record);
        return true;
    }
    socket->chose_port = true;
    socket->record.stream = stream;
    *record = &socket->record;
    return true;
}

/* ---- Waiting ---- */

SocketLimit socket_limit(bool tries_once, const struct timeval *limit)
{
    SocketLimit result = { .tries_once = tries_once, .has_end = limit->tv_sec != 0 || limit->tv_usec != 0 };
    struct timespec now;

    if (!result.has_end || tries_once)
        return result;
    clock_gettime(CLOCK_MONOTONIC, &now);
    now.tv_sec += limit->tv_sec;
    now.tv_nsec += limit->tv_usec * 1000;
    if (now.tv_nsec >= 1000000000) {
        now.tv_nsec -= 1000000000;
        now.tv_sec++;
    }
    until_time(&result.until, CLOCK_MONOTONIC, &now);
    return result;
}

uint32_t socket_limit_left(const SocketLimit *limit)
{
    return limit->tries_once ? 0 : piece_of(limit->has_end ? &limit->until : NULL);
}

Error socket_wait(Socket *socket, Stream *stream, WaitFor wanted, const SocketLimit *limit)
{
    const uint32_t left = socket_limit_left(limit);

    if (!socket->local || socket->type == SOCK_DGRAM)
        return wait_for_stream(own_thread(), stream, wanted, left);
    __lock(socket->lock);

    Stream *const server = local_look(socket);

    __unlock(socket->lock);

    Wait waits[] = { { HANDLE(stream), wanted, false }, { HANDLE(server), WAIT_READ, false }, { 0 } };
    const Error e = wait_for_streams(own_thread(), waits, server ? 2 : 1, left);

    return server && e == ERROR_GONE ? OK : e; /* another thread has closed one of them */
}

/* One with a limit in time never goes on after the function of a signal, as in Linux. */
bool socket_goes_on(Error e, const SocketLimit *limit)
{
    return e == ERROR_INTERRUPTED && (limit->has_end ? signals_repeat_sleep() : signals_repeat_wait());
}
