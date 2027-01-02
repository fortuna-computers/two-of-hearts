/* posix.1: local sockets, of AF_UNIX, on streams in the `shared` of the programs. Full description:
 * doc/internals/posix.md, "Local sockets". What they share with those of the network is in the other files socket-*.c. */
#include "sockets.h"

#include <limits.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../base2h/folder.h"
#include "../base2h/random.h"

#define VERSION "1" /* of the message of connect */
#define MESSAGE_MOST 8192 /* bytes of one of SOCK_DGRAM */
#define REQUEST_SIZE (sizeof VERSION " " + LOCAL_NAME_SIZE + LOCAL_PATH_SIZE)
#define PATH_START offsetof(struct sockaddr_un, sun_path)

#define OPEN_ENDING ".open" /* beside a server's stream: a pipe that it holds open to write, so that it ends with it */

/* The four streams of a connection, by what follows its name. */
enum { TO_SERVER, TO_CLIENT, BESIDE_TO_SERVER, BESIDE_TO_CLIENT, CONNECTION_STREAMS };
static const char *const endings[CONNECTION_STREAMS] = { ".to-server", ".to-client", ".beside-to-server",
                                                         ".beside-to-client" };

static const char *const kinds[] = { [LOCAL_SERVER] = "server", [LOCAL_MESSAGES] = "messages",
                                     [LOCAL_CONNECTION] = "connection" };

typedef char LocalName[LOCAL_NAME_SIZE];

/* ---- Names ---- */

/* The number of the program in whose `shared` it is. 0: it isn't such a path. */
static int program_of(const char *path, const char **rest)
{
    static const char before[] = "/proc/", after[] = "/shared/socket-";
    char *end;

    if (strncmp(path, before, sizeof before - 1) != 0)
        return 0;

    const long number = strtol(path + sizeof before - 1, &end, 10);

    if (number <= 0 || number > INT_MAX || strncmp(end, after, sizeof after - 1) != 0)
        return 0;
    *rest = end + sizeof after - 1;
    return (int)number;
}

LocalKind local_kind(const char *path)
{
    const char *rest;

    if (strlen(path) >= LOCAL_NAME_SIZE || !program_of(path, &rest))
        return LOCAL_NONE;
    for (LocalKind kind = LOCAL_SERVER; kind <= LOCAL_CONNECTION; kind++) {
        const size_t length = strlen(kinds[kind]);

        if (strncmp(rest, kinds[kind], length) == 0 && rest[length] == '-')
            return kind;
    }
    return LOCAL_NONE;
}

/* A new one of this program. The last part is so that an old link doesn't lead to it after a restart. */
static Error make_name(LocalKind kind, LocalName name)
{
    static unsigned made;
    uint32_t other = 0;
    const Error e = b2h_random(&other, sizeof other);

    snprintf(name, LOCAL_NAME_SIZE, "/proc/%d/shared/socket-%s-%u-%08x", (int)getpid(), kinds[kind],
             __atomic_add_fetch(&made, 1, __ATOMIC_RELAXED), (unsigned)other);
    return e;
}

static void with_ending(const char *name, const char *ending, LocalName path)
{
    snprintf(path, LOCAL_NAME_SIZE, "%s%s", name, ending);
}

static void remove_ending(const char *name, const char *ending)
{
    LocalName path;

    with_ending(name, ending, path);
    res2h_remove(path);
}

void local_remove(const char *target)
{
    res2h_remove(target);
    if (local_kind(target) == LOCAL_SERVER)
        remove_ending(target, OPEN_ENDING);
}

static void close_stream(Stream **stream)
{
    Stream *old = __atomic_exchange_n(stream, NULL, __ATOMIC_ACQ_REL);

    if (old)
        res2h_stream_close(old);
}

/* ---- Addresses ---- */

static int take_address(const struct sockaddr *from, socklen_t size, char path[LOCAL_PATH_SIZE])
{
    if (size <= PATH_START || size > sizeof(struct sockaddr_un) || from->sa_family != AF_UNIX)
        return failed(EINVAL);
    memcpy(path, (const char *)from + PATH_START, size - PATH_START);
    path[size - PATH_START] = '\0';
    return *path ? 0 : failed(EINVAL); /* a name that begins with a zero is Linux's own */
}

int local_give_address(const char *path, struct sockaddr *to, socklen_t *size)
{
    char all[PATH_START + LOCAL_PATH_SIZE] = { 0 };
    const sa_family_t family = AF_UNIX;
    const size_t has = PATH_START + (*path ? strlen(path) + 1 : 0);

    if (*size > INT_MAX)
        return failed(EINVAL);
    memcpy(all, &family, sizeof family);
    strcpy(all + PATH_START, path);
    memcpy(to, all, *size < has ? *size : has);
    *size = (socklen_t)has;
    return 0;
}

/* The stream of who is at this path, which needs not be there any more. 0, or -1 and errno. */
static int find_name(const char *path, LocalKind wanted, LocalName name)
{
    Thing *thing = find_thing(path, true);

    if (!thing)
        return -1;

    const LocalKind kind = thing->special == IS_LOCAL_SOCKET ? local_kind(thing->target) : LOCAL_NONE;

    if (kind)
        strcpy(name, thing->target);
    free(thing);
    return kind == wanted ? 0 : failed(kind ? EPROTOTYPE : ECONNREFUSED);
}

/* ---- The streams of a connection ---- */

static void remove_connection(const char *name)
{
    for (int i = 0; i < CONNECTION_STREAMS; i++)
        remove_ending(name, endings[i]);
}

static Error create_connection(LocalName name)
{
    Error e = make_name(LOCAL_CONNECTION, name);
    LocalName path;

    for (int i = 0; e == OK && i < CONNECTION_STREAMS; i++) {
        const bool beside = i >= BESIDE_TO_SERVER;

        with_ending(name, endings[i], path);
        e = res2h_create_stream(path, &(StreamOptions){ .pipe = !beside, .message = beside ? 200 : 0,
                                                        .queue = beside ? 1000 : 0 });
    }
    if (e != OK)
        remove_connection(name);
    return e;
}

static Error open_ending(const char *name, int which, unsigned how, Stream **stream)
{
    LocalName path;

    with_ending(name, endings[which], path);
    return res2h_stream_open(path, how, stream, 0);
}

/* One side. After an error some are open, and closing the socket closes them. */
static Error open_connection(Socket *socket, const char *name, bool is_server)
{
    Stream *reader = NULL;
    Error e = open_ending(name, is_server ? TO_SERVER : TO_CLIENT, OPEN_READ, &reader);

    if (e == OK) {
        __atomic_store_n(&socket->record.stream, reader, __ATOMIC_RELEASE);
        e = open_ending(name, is_server ? TO_CLIENT : TO_SERVER, OPEN_WRITE, &socket->local->writer);
    }
    if (e == OK)
        e = open_ending(name, is_server ? BESIDE_TO_CLIENT : BESIDE_TO_SERVER, OPEN_WRITE, &socket->local->sent);
    if (e == OK)
        e = open_ending(name, is_server ? BESIDE_TO_SERVER : BESIDE_TO_CLIENT, OPEN_READ, &socket->local->received);
    if (e == OK)
        socket->state = SOCKET_CONNECTED;
    return e;
}

/* Nobody will accept it: the client then finds it ended. */
static void refuse_connection(const char *name)
{
    Stream *stream;

    if (open_ending(name, TO_CLIENT, OPEN_WRITE, &stream) == OK)
        res2h_stream_close(stream);
    if (open_ending(name, TO_SERVER, OPEN_READ, &stream) == OK)
        res2h_stream_close(stream);
    remove_connection(name);
}

/* ---- Making one ---- */

bool local_make(Socket *socket)
{
    socket->local = calloc(1, sizeof *socket->local);
    return socket->local != NULL;
}

static Socket *make_socket(int type)
{
    Socket *socket = socket_make(type);

    if (socket && !local_make(socket)) {
        socket_release(socket);
        return NULL;
    }
    return socket;
}

/* A server's stream, or the one that messages come to. With the lock. */
static Error begin_stream(Socket *socket)
{
    LocalSide *local = socket->local;
    const bool is_server = socket->type == SOCK_STREAM;
    const StreamOptions requests = { .message = REQUEST_SIZE }, one_writer = { .pipe = true, .queue = 16 },
                        messages = { .pipe = true, .message = LOCAL_PATH_SIZE + MESSAGE_MOST,
                                     .queue = 2 * (LOCAL_PATH_SIZE + MESSAGE_MOST) };
    LocalName name, open_path;
    Stream *reader;
    Error e = make_name(is_server ? LOCAL_SERVER : LOCAL_MESSAGES, name);

    if (e == OK)
        e = res2h_create_stream(name, is_server ? &requests : &messages);
    if (e != OK)
        return e;
    strcpy(local->name, name);
    with_ending(name, is_server ? OPEN_ENDING : "", open_path);
    if (is_server)
        e = res2h_create_stream(open_path, &one_writer);
    if (e == OK) /* with this one messages never look ended */
        e = res2h_stream_open(open_path, OPEN_WRITE, &local->writer, 0);
    if (e == OK)
        e = res2h_stream_open(name, OPEN_READ, &reader, 0);
    if (e == OK)
        __atomic_store_n(&socket->record.stream, reader, __ATOMIC_RELEASE);
    else
        socket_drop_stream(socket);
    return e;
}

int local_begin_messages(Socket *socket)
{
    if (socket_stream(socket))
        return 0;

    const Error e = begin_stream(socket);

    if (e == OK && socket->state == SOCKET_NEW)
        socket->state = SOCKET_BOUND;
    return result_of(e);
}

/* With the lock. */
static int bind_path(Socket *socket, const char *path, const char *full)
{
    if (socket->closed)
        return failed(EBADF);
    if (*socket->local->here || (socket->type == SOCK_STREAM && socket->state != SOCKET_NEW))
        return failed(EINVAL);

    const bool had_stream = socket_stream(socket) != NULL;
    Error e = had_stream ? OK : begin_stream(socket);

    if (e != OK)
        return result_of(e);
    e = b2h_link_create(full, socket->local->name);
    if (e != OK) {
        failed_to_create(full, e);

        const int error = errno == EEXIST ? EADDRINUSE : errno;

        if (!had_stream)
            socket_drop_stream(socket);
        return failed(error);
    }
    strcpy(socket->local->here, path);
    if (socket->state == SOCKET_NEW)
        socket->state = SOCKET_BOUND;
    return 0;
}

int local_bind(Socket *socket, const struct sockaddr *address, socklen_t size)
{
    char path[LOCAL_PATH_SIZE], full[FOLDER_PATH_SIZE];

    if (take_address(address, size, path) < 0 || full_path(path, full) < 0)
        return -1;
    __lock(socket->lock);

    const int result = bind_path(socket, path, full);

    __unlock(socket->lock);
    return result;
}

/* ---- Connecting ---- */

/* "1 <name of the connection> <the client's path>", which may have spaces, or nothing. */
static size_t write_request(const Socket *socket, const char *name, char request[REQUEST_SIZE])
{
    return (size_t)snprintf(request, REQUEST_SIZE, VERSION " %s %s", name, socket->local->here);
}

/* false: not one of ours. */
static bool read_request(char *request, const char **name, const char **path)
{
    if (strncmp(request, VERSION " ", sizeof VERSION) != 0)
        return false;
    *name = request + sizeof VERSION;

    char *space = strchr(*name, ' ');

    if (!space || strlen(space + 1) >= LOCAL_PATH_SIZE)
        return false;
    *space = '\0';
    *path = space + 1;
    return local_kind(*name) == LOCAL_CONNECTION;
}

/* Whether nobody holds this pipe open to write any more. Not yet, also if another thread asks at the same moment: who
 * goes on for that finds it out at the next look. */
static bool has_ended(Stream *pipe)
{
    char nothing;

    return res2h_stream_read(pipe, &nothing, 0, NULL, 0) != ERROR_TIME_LIMIT;
}

/* Tells the server, and waits for room there. 0, or a number of errno. The connection isn't the socket's yet, so that
 * the lock isn't held. */
static int send_request(const Socket *socket, const char *server_name, const char *name, Stream *server_open,
                        const SocketLimit *limit)
{
    char request[REQUEST_SIZE];
    const size_t size = write_request(socket, name, request);
    Stream *server;
    Error e = res2h_stream_open(server_name, OPEN_WRITE, &server, 0);

    if (e != OK)
        return ECONNREFUSED;
    signals_begin_wait();
    for (;;) {
        e = res2h_stream_write(server, request, size, NULL, 0);
        if (e != ERROR_TIME_LIMIT || limit->tries_once)
            break;

        Wait waits[] = { { HANDLE(server), WAIT_WRITE, false }, { HANDLE(server_open), WAIT_READ, false }, { 0 } };

        e = has_ended(server_open) ? ERROR_GONE : wait_for_streams(own_thread(), waits, 2, socket_limit_left(limit));
        if (e != OK && !socket_goes_on(e, limit))
            break;
    }
    res2h_stream_close(server);
    /* A server that closes takes its last requests after this stream has ended. So if it hasn't yet, it will see ours. */
    if (e == ERROR_GONE || (e == OK && has_ended(server_open)))
        return ECONNREFUSED;
    return e == ERROR_TIME_LIMIT ? EAGAIN : error_to_errno(e);
}

/* Why it can't connect now: 0, or a number of errno. */
static int check_free(Socket *socket)
{
    __lock(socket->lock);

    const int error = socket->closed                          ? EBADF
                      : socket->state == SOCKET_CONNECTED     ? EISCONN
                      : socket->state == SOCKET_LISTENING     ? EINVAL
                                                              : 0;

    __unlock(socket->lock);
    return error;
}

/* Moves the connection to the socket. The path of bind stays where it is, and leads nowhere. */
static int take_connection(Socket *socket, Socket *made)
{
    __lock(socket->lock);

    const int error = socket->closed ? EBADF : socket->state == SOCKET_CONNECTED ? EISCONN : 0;

    if (!error) {
        socket_drop_stream(socket);
        strcpy(made->local->here, socket->local->here);
        *socket->local = *made->local;
        __atomic_store_n(&socket->record.stream, made->record.stream, __ATOMIC_RELEASE);
        socket->state = SOCKET_CONNECTED;
        *made->local = (LocalSide){ 0 };
        made->record.stream = NULL;
    }
    __unlock(socket->lock);
    return error;
}

/* made: a new socket, which has the connection until it is whole. 0, or a number of errno. */
static int connect_stream(Socket *socket, Socket *made, const char *server_name, const char *path, bool tries_once)
{
    const SocketLimit limit = socket_limit(tries_once, &socket->options.send_limit);
    LocalName open_path, name;
    const char *rest;

    with_ending(server_name, OPEN_ENDING, open_path);
    if (res2h_stream_open(open_path, OPEN_READ, &made->local->other, 0) != OK)
        return ECONNREFUSED;

    int error = check_free(socket);

    if (error)
        return error;

    Error e = create_connection(name);

    if (e != OK)
        return error_to_errno(e);
    e = open_connection(made, name, false);
    error = e == OK ? send_request(socket, server_name, name, made->local->other, &limit) : error_to_errno(e);

    if (error) {
        remove_connection(name);
        return error;
    }
    strcpy(made->local->name, name);
    strcpy(made->local->there, path);
    made->local->program = program_of(server_name, &rest);
    return take_connection(socket, made);
}

static int connect_messages(Socket *socket, const char *name, const char *path)
{
    Stream *stream;
    const char *rest;

    if (res2h_stream_open(name, OPEN_WRITE, &stream, 0) != OK)
        return failed(ECONNREFUSED);
    __lock(socket->lock);
    close_stream(&socket->local->other);
    if (!socket->closed) {
        socket->local->other = stream;
        socket->local->program = program_of(name, &rest);
        strcpy(socket->local->there, path);
        socket->state = SOCKET_CONNECTED;
    }

    const bool closed = socket->closed;

    __unlock(socket->lock);
    if (closed)
        res2h_stream_close(stream);
    return closed ? failed(EBADF) : 0;
}

/* Of messages: nowhere to send to. With the lock. */
static void forget_other(Socket *socket)
{
    close_stream(&socket->local->other);
    socket->local->there[0] = '\0';
    socket->local->program = 0;
    socket->state = socket_stream(socket) ? SOCKET_BOUND : SOCKET_NEW;
}

int local_connect(Socket *socket, const struct sockaddr *address, socklen_t size, bool tries_once)
{
    char path[LOCAL_PATH_SIZE];
    LocalName name;
    const bool is_stream = socket->type == SOCK_STREAM;

    if (!is_stream && size >= sizeof address->sa_family && address->sa_family == AF_UNSPEC) {
        __lock(socket->lock);
        forget_other(socket);
        __unlock(socket->lock);
        return 0;
    }
    if (take_address(address, size, path) < 0 || find_name(path, is_stream ? LOCAL_SERVER : LOCAL_MESSAGES, name) < 0)
        return -1;
    if (!is_stream)
        return connect_messages(socket, name, path);

    Socket *made = make_socket(SOCK_STREAM);

    if (!made)
        return -1;

    const int error = connect_stream(socket, made, name, path, tries_once);
    made->record.actions->close(&made->record);
    socket_release(made);
    return error ? failed(error) : 0;
}

/* ---- Before it is accepted ---- */

/* The server takes the names away when it accepts. */
Stream *local_look(Socket *socket)
{
    LocalSide *local = socket->local;
    LocalName path;

    if (socket->type != SOCK_STREAM || !local->other)
        return NULL;
    with_ending(local->name, endings[TO_SERVER], path);

    const bool waits = res2h_exists(path);

    if (waits && !has_ended(local->other))
        return local->other;
    if (waits)
        refuse_connection(local->name);
    local->name[0] = '\0';
    close_stream(&local->other);
    return NULL;
}

bool local_waits_for_accept(Socket *socket)
{
    if (!socket->local || socket->type != SOCK_STREAM || !__atomic_load_n(&socket->local->other, __ATOMIC_ACQUIRE))
        return false;
    __lock(socket->lock);

    const bool waits = local_look(socket) != NULL;

    __unlock(socket->lock);
    return waits;
}

/* ---- Accepting ---- */

/* ERROR_FILE_NOT_FOUND: what came is no request. */
static Error next_request(Stream *server, char request[REQUEST_SIZE + 1], const char **name, const char **path)
{
    size_t size = 0;
    const Error e = res2h_stream_read(server, request, REQUEST_SIZE, &size, 0);

    if (e != OK)
        return e;
    request[size] = '\0';
    return read_request(request, name, path) ? OK : ERROR_FILE_NOT_FOUND;
}

Error local_visitor(Stream *server, Socket **visitor)
{
    char request[REQUEST_SIZE + 1];
    const char *name, *path, *rest;
    Socket *made = make_socket(SOCK_STREAM);
    Error e = made ? next_request(server, request, &name, &path) : ERROR_NO_MEMORY;

    if (e == OK) {
        e = open_connection(made, name, true);
        if (e == OK)
            remove_connection(name);
        else if (e != ERROR_FILE_NOT_FOUND)
            refuse_connection(name);
    }
    if (e != OK) {
        if (made) {
            made->record.actions->close(&made->record);
            socket_release(made);
        }
        return e;
    }
    strcpy(made->local->there, path);
    made->local->program = program_of(name, &rest);
    *visitor = made;
    return OK;
}

/* ---- Ending ---- */

/* Those that wait are refused. After its `.open` has ended, so that none comes later: send_request looks at it last. */
static void refuse_visitors(Stream *server)
{
    char request[REQUEST_SIZE + 1];
    const char *name, *path;
    Error e;

    do {
        e = next_request(server, request, &name, &path);
        if (e == OK)
            refuse_connection(name);
    } while (e == OK || e == ERROR_FILE_NOT_FOUND);
}

void local_drop(Socket *socket)
{
    LocalSide *local = socket->local;
    const LocalKind kind = local_kind(local->name);
    const char *rest;
    const bool is_own = kind && program_of(local->name, &rest) == getpid(); /* and not the parent's */

    if (kind == LOCAL_CONNECTION)
        local_look(socket); /* one that may still be accepted keeps its names, so that the server finds what was sent */
    close_stream(&local->writer);
    if ((kind == LOCAL_SERVER || kind == LOCAL_MESSAGES) && is_own && !local->is_handed_over) {
        local_remove(local->name);
        if (kind == LOCAL_SERVER && socket_stream(socket))
            refuse_visitors(socket_stream(socket));
    }
    local->name[0] = '\0';
    close_stream(&local->sent);
    close_stream(&local->received);
    close_stream(&local->other);
}

/* ---- Messages: each has before its bytes the sender's path, with a zero ---- */

void local_split_message(Socket *socket, char *message, size_t *size)
{
    const size_t length = strnlen(message, *size);

    if (length == *size || length >= LOCAL_PATH_SIZE) { /* another program's: all of it is the message */
        socket->local->sender[0] = '\0';
        return;
    }
    strcpy(socket->local->sender, message);
    *size -= length + 1;
    memmove(message, message + length + 1, *size);
}

/* Where to send to: the stream of connect, or that of the address, and then *opened is it too. 0, or -1 and errno. */
static int find_destination(Socket *socket, const struct sockaddr *address, socklen_t address_size, Stream **to,
                            Stream **opened)
{
    char path[LOCAL_PATH_SIZE];
    LocalName name;

    *opened = NULL;
    if (address) {
        if (take_address(address, address_size, path) < 0 || find_name(path, LOCAL_MESSAGES, name) < 0)
            return -1;
        if (res2h_stream_open(name, OPEN_WRITE, opened, 0) != OK)
            return failed(ECONNREFUSED);
    }
    __lock(socket->lock);
    *to = address ? *opened : socket->local->other;

    const int error = socket->closed ? EBADF : socket->sending_ended ? EPIPE : !*to ? ENOTCONN : 0;

    __unlock(socket->lock);
    if (error && *opened)
        res2h_stream_close(*opened);
    return error ? failed(error) : 0;
}

/* 0, or a number of errno. */
static int send_whole(Socket *socket, Stream *to, const char *message, size_t size, const SocketLimit *limit)
{
    signals_begin_wait();
    for (;;) {
        Error e = res2h_stream_write(to, message, size, NULL, 0);

        if (e == OK)
            return 0;
        if (e == ERROR_TIME_LIMIT) {
            if (limit->tries_once)
                return EAGAIN;
            e = wait_for_stream(own_thread(), to, WAIT_WRITE, socket_limit_left(limit));
            if (e == OK || socket_goes_on(e, limit))
                continue;
        }
        if (e == ERROR_TIME_LIMIT)
            return EAGAIN;
        if (e != ERROR_STREAM_NO_READER && e != ERROR_GONE)
            return error_to_errno(e);
        /* It has closed. As in Linux, this is told once, and then there is no connection. */
        __lock(socket->lock);

        const bool closed = socket->closed;

        if (socket->local->other == to)
            forget_other(socket);
        __unlock(socket->lock);
        return closed ? EBADF : ECONNREFUSED;
    }
}

ssize_t local_send_message(Socket *socket, const void *from, size_t size, bool tries_once, const struct sockaddr *address,
                           socklen_t address_size)
{
    const SocketLimit limit = socket_limit(tries_once, &socket->options.send_limit);
    Stream *to, *opened;

    if (size > MESSAGE_MOST)
        return failed(EMSGSIZE);
    if (find_destination(socket, address, address_size, &to, &opened) < 0)
        return -1;

    const size_t before = strlen(socket->local->here) + 1;
    char *message = malloc(before + size);
    int error = ENOMEM;

    if (message) {
        strcpy(message, socket->local->here);
        if (size > 0)
            memcpy(message + before, from, size);
        error = send_whole(socket, to, message, before + size, &limit);
    }
    free(message);
    if (opened)
        res2h_stream_close(opened);
    return error ? failed(error) : (ssize_t)size;
}

/* ---- Two at once ---- */

static Error pair_connection(Socket *sides[2])
{
    LocalName name;
    Error e = create_connection(name);

    if (e != OK)
        return e;
    for (int i = 0; e == OK && i < 2; i++)
        e = open_connection(sides[i], name, i == 1);
    remove_connection(name);
    return e;
}

static Error pair_messages(Socket *sides[2])
{
    Error e = begin_stream(sides[0]);

    if (e == OK)
        e = begin_stream(sides[1]);
    for (int i = 0; e == OK && i < 2; i++) {
        e = res2h_stream_open(sides[1 - i]->local->name, OPEN_WRITE, &sides[i]->local->other, 0);
        sides[i]->state = SOCKET_CONNECTED;
    }
    for (int i = 0; i < 2; i++)
        if (*sides[i]->local->name) {
            local_remove(sides[i]->local->name);
            sides[i]->local->name[0] = '\0';
        }
    return e;
}

static void give_up_pair(Socket *sides[2])
{
    for (int i = 0; i < 2; i++)
        if (sides[i]) {
            sides[i]->record.actions->close(&sides[i]->record);
            socket_release(sides[i]);
        }
}

PUBLIC int socketpair(int domain, int type, int protocol, int numbers[2])
{
    const int flags = type & (SOCK_NONBLOCK | SOCK_CLOEXEC);

    type &= ~flags;
    if (domain != AF_UNIX)
        return failed(domain == AF_INET ? EOPNOTSUPP : EAFNOSUPPORT);
    if (type < SOCK_STREAM || type > SOCK_PACKET)
        return failed(EINVAL);
    if ((type != SOCK_STREAM && type != SOCK_DGRAM) || (protocol != 0 && protocol != PF_UNIX))
        return failed(EPROTONOSUPPORT);

    Socket *sides[2] = { make_socket(type), make_socket(type) };
    Error e = !sides[0] || !sides[1] ? ERROR_NO_MEMORY : type == SOCK_STREAM ? pair_connection(sides) : pair_messages(sides);

    if (e != OK) {
        give_up_pair(sides);
        return result_of(e);
    }
    sides[0]->local->program = sides[1]->local->program = getpid();

    const int first = socket_give_number(sides[0], flags);

    if (first < 0) {
        sides[0] = NULL; /* it is gone */

        const int error = errno;

        give_up_pair(sides);
        return failed(error);
    }

    const int second = socket_give_number(sides[1], flags);

    if (second < 0) {
        const int error = errno;

        descriptor_close(first);
        return failed(error);
    }
    numbers[0] = first;
    numbers[1] = second;
    return 0;
}

/* ---- To a child, and from the parent ---- */

const char *const local_labels[LOCAL_MORE] = { ".write", ".sent", ".received", ".other" };

/* 1 and 2 are for writing, as those of /dev/tty, so that also a program without this library can use them. */
static bool is_for_writing(int number)
{
    return number == 1 || number == 2;
}

bool local_hand_over(int number, Stream *all[1 + LOCAL_MORE])
{
    Socket *socket = socket_hold(number, NULL);

    if (!socket)
        return false;

    LocalSide *local = socket->local;

    if (local) {
        __lock(socket->lock);

        Stream *const reader = socket_stream(socket);
        const bool swaps = is_for_writing(number) && local->writer && socket->state == SOCKET_CONNECTED &&
                           socket->type == SOCK_STREAM;

        local_look(socket);
        all[0] = swaps ? local->writer : reader;
        all[1] = swaps ? reader : local->writer;
        all[2] = local->sent;
        all[3] = local->received;
        all[4] = local->other;
        local->is_handed_over = true;
        __unlock(socket->lock);
    }
    socket_release(socket);
    return local != NULL;
}

static Stream *given(int number, const char *more)
{
    static const char *const names[] = { "input", "output", "error" };
    char label[sizeof "output" + sizeof ".received"];
    Stream *stream;

    if (number < 3)
        snprintf(label, sizeof label, "%s%s", names[number], more);
    else
        snprintf(label, sizeof label, "%d%s", number, more);
    return res2h_get_inherited_stream(label, &stream) == OK ? stream : NULL;
}

/* Whether this stream of a connection, by its path, is the one that this side reads, and whether it is the client's. */
static void read_side(const char *path, bool *is_server, bool is_reader)
{
    const char *ending = strrchr(path, '.');
    const bool to_server = ending && strcmp(ending, endings[TO_SERVER]) == 0;

    *is_server = is_reader ? to_server : !to_server;
}

bool local_take_over(int number, Stream *stream, const char *path, Socket **result)
{
    const LocalKind kind = local_kind(path);
    Stream *const sent = given(number, ".sent"), *const second = given(number, ".write");
    const char *rest;

    /* One of our own programs gave only a part of it: a plain stream. */
    if (!second && !sent)
        return true;

    Socket *socket = make_socket(kind == LOCAL_MESSAGES ? SOCK_DGRAM : SOCK_STREAM);

    if (!socket)
        return false;

    LocalSide *local = socket->local;
    const bool swaps = is_for_writing(number) && kind == LOCAL_CONNECTION && second;

    socket->record.stream = swaps ? second : stream;
    local->writer = swaps ? stream : second;
    local->sent = sent;
    local->received = given(number, ".received");
    local->other = given(number, ".other");
    if (kind == LOCAL_CONNECTION) {
        bool is_server;

        read_side(path, &is_server, !swaps);
        socket->state = SOCKET_CONNECTED;
        socket->sending_ended = !local->writer;
        if (is_server) /* the client has made the names, so its number is in them */
            local->program = program_of(path, &rest);
        if (local->other) /* it waits to be accepted */
            snprintf(local->name, sizeof local->name, "%.*s", (int)(strrchr(path, '.') - path), path);
    } else {
        socket->state = kind == LOCAL_SERVER  ? SOCKET_LISTENING
                        : local->other        ? SOCKET_CONNECTED
                                              : SOCKET_BOUND;
    }
    *result = socket;
    return true;
}
