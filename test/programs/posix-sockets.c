/* Sockets of TCP in posix.1, compared with Linux: posix-compare.h. All at 127.0.0.1, which needs no network. The
 * ports are of the system's choice, and never in a line. */
#include <arpa/inet.h>
#include <dirent.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/uio.h>
#include <time.h>

#ifndef ON_LINUX
#define ITSELF "/tmp/posix-sockets.prog"
#include "posix-sockets-linux.h"
#endif
#include "posix-compare.h"
#include "posix-children.h"

#define GIVEN 20 /* the number that a child gets */

static struct sockaddr_in local(uint16_t port)
{
    return (struct sockaddr_in){ .sin_family = AF_INET, .sin_port = htons(port),
                                 .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
}

static uint16_t port_of(int number)
{
    struct sockaddr_in address;
    socklen_t size = sizeof address;

    MUST(getsockname(number, (struct sockaddr *)&address, &size) == 0);
    return ntohs(address.sin_port);
}

static int bind_to(int number, uint16_t port)
{
    const struct sockaddr_in address = local(port);

    return bind(number, (const struct sockaddr *)&address, sizeof address);
}

static int connect_to(int number, uint16_t port)
{
    const struct sockaddr_in address = local(port);

    return connect(number, (const struct sockaddr *)&address, sizeof address);
}

static int new_socket(void)
{
    const int number = socket(AF_INET, SOCK_STREAM, 0);

    MUST(number >= 0);
    return number;
}

static int new_server(uint16_t *port)
{
    const int server = new_socket();

    MUST(bind_to(server, 0) == 0 && listen(server, 5) == 0);
    *port = port_of(server);
    return server;
}

/* A connection, whose two sides are both here. */
static void new_pair(int *client, int *visitor)
{
    uint16_t port;
    const int server = new_server(&port);

    *client = new_socket();
    MUST(connect_to(*client, port) == 0);
    *visitor = accept(server, NULL, NULL);
    MUST(*visitor >= 0 && close(server) == 0);
}

static void close_all(int first, int second)
{
    MUST(close(first) == 0 && close(second) == 0);
}

static void sleep_for(int ms)
{
    nanosleep(&(struct timespec){ .tv_nsec = ms * 1000000L }, NULL);
}

static const char *poll_text(int number, int events, int limit_ms)
{
    static char text[40];
    struct pollfd one = { .fd = number, .events = (short)events };
    const int ready = poll(&one, 1, limit_ms);

    snprintf(text, sizeof text, "%d%s%s", ready, one.revents & POLLIN ? " read" : "",
             one.revents & POLLOUT ? " write" : "");
    return text;
}

static const char *address_text(const struct sockaddr_in *address)
{
    static char text[60];

    snprintf(text, sizeof text, "family %d, %s, %s port", address->sin_family, inet_ntoa(address->sin_addr),
             address->sin_port ? "a" : "no");
    return text;
}

/* ---- Making and naming ---- */

static void names(void)
{
    struct sockaddr_in address = local(0), other;
    socklen_t size = sizeof address;
    uint16_t port;
    const int first = new_socket(), second = new_socket();

    CALL(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP) - first);
    MUST(close(second + 1) == 0);
    CALL(socket(AF_INET, SOCK_STREAM, IPPROTO_UDP));
    CALL(socket(AF_INET, SOCK_RAW, 0));
    CALL(socket(12345, SOCK_STREAM, 0));
    CALL(socket(AF_INET, 77, 0));
    CALL_OURS("-1 EAFNOSUPPORT", socket(AF_INET6, SOCK_STREAM, 0) < 0 ? -1 : 0); /* the drivers have only IPv4 */
#ifdef ON_LINUX
    close_range(second + 1, 30, 0);
#endif

    CALL(getsockname(first, (struct sockaddr *)&address, &size));
    SAY("%s, size %d", address_text(&address), (int)size);
    CALL(getpeername(first, (struct sockaddr *)&address, &size));
    CALL(bind_to(first, 0));
    size = 100;
    CALL(getsockname(first, (struct sockaddr *)&address, &size));
    SAY("%s, size %d", address_text(&address), (int)size);
    size = 4; /* cut */
    memset(&other, 0x55, sizeof other);
    CALL(getsockname(first, (struct sockaddr *)&other, &size));
    SAY("size %d, %s, then %x", (int)size, memcmp(&other, &address, 4) == 0 ? "the same" : "another",
        ((unsigned char *)&other)[4]);
    size = (socklen_t)-1;
    CALL(getsockname(first, (struct sockaddr *)&other, &size));
    CALL(bind_to(first, 0));

    port = port_of(first);
    CALL(bind_to(second, port));
    address = local(0);
    CALL(bind(second, (struct sockaddr *)&address, 8));
    address.sin_family = AF_INET6;
    CALL(bind(second, (struct sockaddr *)&address, sizeof address));
    address = local(0);
    address.sin_addr.s_addr = inet_addr("192.0.2.1"); /* of nobody */
    CALL(bind(second, (struct sockaddr *)&address, sizeof address));
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    CALL(bind(second, (struct sockaddr *)&address, sizeof address));
    size = sizeof address;
    MUST(getsockname(second, (struct sockaddr *)&address, &size) == 0);
    SAY("any: %s", address_text(&address));
    close_all(first, second);

    CALL(bind_to(0, 0));
    CALL(bind_to(77, 0));
    CALL(listen(0, 1));
    CALL(connect_to(0, 1));
    CALL(accept(0, NULL, NULL));
    CALL(recv(0, &address, 1, 0));
    CALL(send(0, "x", 1, 0));
    CALL(getsockname(0, (struct sockaddr *)&address, &size));
    CALL(shutdown(0, SHUT_RD));
    CALL(sockatmark(0));
    CALL(sockatmark(77));
}

static void texts(void)
{
    struct in_addr address = { 0 };
    char text[INET_ADDRSTRLEN];

    CALL(inet_pton(AF_INET, "10.1.2.3", &address));
    SAY("%s", inet_ntop(AF_INET, &address, text, sizeof text));
    CALL(inet_pton(AF_INET, "10.1.2", &address));
    CALL(inet_pton(AF_INET, "10.1.2.300", &address));
    CALL(inet_pton(77, "10.1.2.3", &address));
    SAY("%s", inet_ntop(AF_INET, &address, text, 5) ? "fits" : error_name());
    CALL(inet_aton("10.258", &address));
    SAY("%s", inet_ntoa(address));
    CALL(inet_aton("10.x", &address));
    SAY("%x %x", (unsigned)inet_addr("nobody"), (unsigned)ntohl(inet_addr("1.2.3.4")));
    SAY("%x %x %x %x", htons(0x1234), (unsigned)htonl(0x12345678), ntohs(0x1234), (unsigned)ntohl(0x12345678));
}

/* ---- Connecting ---- */

static void connections(void)
{
    char piece[20] = "";
    struct sockaddr_in address, side;
    socklen_t size = sizeof address;
    struct stat info;
    uint16_t port;
    const int server = new_server(&port), client = new_socket();

    CALL_OURS("-1 ENOTCONN", send(client, "x", 1, MSG_NOSIGNAL)); /* as POSIX says; Linux: EPIPE */
    CALL(recv(client, piece, 1, 0));
    CALL(read(client, piece, 1));
    CALL(connect(client, (struct sockaddr *)&address, 3));
    CALL(connect_to(client, port));
    CALL(connect_to(client, port));
    CALL(listen(client, 1));
    CALL(bind_to(client, 0));
    CALL(connect_to(server, port));
    CALL(listen(server, 7));
    CALL(recv(server, piece, 1, 0));
    CALL(accept4(server, NULL, NULL, 12345));

    const int visitor = accept4(server, (struct sockaddr *)&address, &size, SOCK_CLOEXEC);

    SAY("%d, %s, size %d", visitor - client, address_text(&address), (int)size);
    SAY("the client's port: %d", ntohs(address.sin_port) == port_of(client));
    SAY("close on exec: %d, flags: %d", fcntl(visitor, F_GETFD), fcntl(visitor, F_GETFL) & (O_ACCMODE | O_NONBLOCK));
    size = sizeof side;
    CALL(getpeername(client, (struct sockaddr *)&side, &size));
    SAY("%s, the server's: %d", address_text(&side), ntohs(side.sin_port) == port);
    size = sizeof side;
    CALL(getpeername(visitor, (struct sockaddr *)&side, &size));
    SAY("the same as accept: %d", memcmp(&side, &address, sizeof side) == 0);
    SAY("the visitor is at the server's port: %d", port_of(visitor) == port);
    CALL(accept(client, NULL, NULL));
    CALL(getpeername(server, (struct sockaddr *)&side, &size));

    CALL(fstat(client, &info));
    SAY("%o", info.st_mode);
    CALL(fstat(server, &info));
    SAY("%o", info.st_mode);
    CALL(lseek(client, 0, SEEK_CUR));
    CALL(isatty(client));
    CALL(fsync(client));
    CALL(ftruncate(client, 0));
    CALL(pread(client, piece, 1, 0));

    CALL(send(client, "hello", 5, 0));
    CALL(recv(visitor, piece, sizeof piece, 0));
    SAY("%s", piece);
    CALL(write(visitor, "and back", 8));
    CALL(read(client, piece, 3));
    CALL(read(client, piece + 3, sizeof piece - 3));
    SAY("%s", piece);
    CALL(recv(client, piece, 1, MSG_DONTWAIT));
    CALL(send(client, "", 0, 0));
    CALL_OURS("0", recv(client, piece, 0, MSG_DONTWAIT)); /* as a read of nothing; Linux waits for something */
    CALL(sockatmark(client));
    CALL(recv(client, piece, 1, MSG_OOB) < 0);
    size = sizeof side;
    CALL(sendto(client, "to", 2, 0, (struct sockaddr *)&side, sizeof side));
    CALL(recvfrom(visitor, piece, sizeof piece, 0, (struct sockaddr *)&side, &size));
    SAY("size %d", (int)size);

    /* It closes here, and the other side has what was sent, and then the end. */
    CALL(write(client, "last", 4));
    CALL(close(client));
    CALL(recv(visitor, piece, sizeof piece, MSG_WAITALL));
    CALL(recv(visitor, piece, sizeof piece, 0));
    CALL(read(visitor, piece, sizeof piece));
    close_all(server, visitor);

    /* Nobody is there, and it can be tried again. */
    const int again = new_socket(), unused = new_socket();

    CALL(shutdown(unused, SHUT_RDWR)); /* in Linux it can't send afterwards */
    CALL(fstat(unused, &info));
    SAY("%o", info.st_mode);
    MUST(close(unused) == 0);
    CALL(connect_to(again, port));
    CALL(getpeername(again, (struct sockaddr *)&side, &size));
    CALL(connect_to(again, port));
    CALL(connect_to(again, 0));

    const int late = new_socket();

    MUST(listen(late, 1) == 0); /* without bind: at all addresses, and any port */
    CALL(connect_to(again, port_of(late)));
    close_all(again, late);

    /* From a port of its own, whose server goes. */
    const int bound = new_socket(), other = new_server(&port);

    MUST(bind_to(bound, 0) == 0);

    const uint16_t own = port_of(bound);

    CALL(connect_to(bound, port));
    SAY("from its own port: %d", port_of(bound) == own);
    size = sizeof address;
    MUST(close(accept(other, (struct sockaddr *)&address, &size)) == 0);
    SAY("the server sees it: %d", ntohs(address.sin_port) == own);
    close_all(bound, other);

    /* 0.0.0.0 is this computer. */
    const int any = new_socket(), third = new_server(&port);

    address = local(port);
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    CALL(connect(any, (struct sockaddr *)&address, sizeof address));
    address.sin_family = AF_UNSPEC; /* undone */
    CALL(connect(any, (struct sockaddr *)&address, sizeof address));
    CALL(getpeername(any, (struct sockaddr *)&side, &size));
    close_all(any, third);
}

/* ---- Without waiting ---- */

static void without_waiting(void)
{
    static char much[65536];
    struct sockaddr_in address;
    char piece[20];
    uint16_t port;
    const int server = new_server(&port);
    int client = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0), visitor, sum = 0;
    ssize_t part, sent = 0, received = 0;
    int error = -1;
    socklen_t size = sizeof error;

    SAY("flags: %d", (fcntl(client, F_GETFL) & O_NONBLOCK) != 0);
    MUST(fcntl(server, F_SETFL, O_NONBLOCK) == 0);
    CALL(accept(server, NULL, NULL));
    SAY("server: %s", poll_text(server, POLLIN | POLLOUT, 0));
    CALL(connect_to(client, port));
    SAY("client: %s", poll_text(client, POLLOUT, 5000));
    CALL(getsockopt(client, SOL_SOCKET, SO_ERROR, &error, &size));
    SAY("error %d", error);
    CALL(connect_to(client, port));
    CALL(connect_to(client, port));
    SAY("server: %s", poll_text(server, POLLIN | POLLOUT, 5000));
    visitor = accept(server, NULL, NULL);
    SAY("the visitor waits: %d", (fcntl(visitor, F_GETFL) & O_NONBLOCK) == 0);
    SAY("client: %s", poll_text(client, POLLIN | POLLOUT, 0));
    CALL(recv(client, piece, sizeof piece, 0));
    CALL(read(client, piece, sizeof piece));

    for (size_t i = 0; i < sizeof much; i++)
        much[i] = (char)(i * 7);
    while ((part = send(client, much, sizeof much, 0)) > 0)
        sent += part;
    SAY("full: %zd %s, something was sent: %d", part, error_name(), sent > 0);
    SAY("client: %s", poll_text(client, POLLOUT, 0));
    SAY("visitor: %s", poll_text(visitor, POLLIN, 5000));
    while (received < sent && (part = recv(visitor, much, sizeof much, 0)) > 0)
        received += part;
    SAY("all came: %d", received == sent);
    SAY("client: %s", poll_text(client, POLLOUT, 5000));
    close_all(client, visitor);

    /* A taken word comes back by select too. */
    fd_set set;

    FD_ZERO(&set);
    FD_SET(server, &set);
    sum = select(server + 1, &set, NULL, NULL, &(struct timeval){ 0 });
    SAY("select: %d", sum);

    /* Refused. */
    MUST(close(server) == 0);
    client = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    CALL(connect_to(client, port));
    MUST(poll(&(struct pollfd){ .fd = client, .events = POLLOUT }, 1, 5000) == 1);
    size = sizeof address;
    CALL(getpeername(client, (struct sockaddr *)&address, &size)); /* which leaves the error for the next */
    size = sizeof error;
    CALL(getsockopt(client, SOL_SOCKET, SO_ERROR, &error, &size));
    SAY("refused: %d", error == ECONNREFUSED);
    CALL(getsockopt(client, SOL_SOCKET, SO_ERROR, &error, &size));
    SAY("once: %d", error);
    MUST(close(client) == 0);
    client = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    CALL(connect_to(client, port));
    MUST(poll(&(struct pollfd){ .fd = client, .events = POLLOUT }, 1, 5000) == 1);
    CALL(connect_to(client, port)); /* tells why */
    CALL(recv(client, piece, 1, 0));
    MUST(close(client) == 0);
}

/* ---- Moving bytes ---- */

static void pieces(void)
{
    char a[4] = "", b[4] = "", piece[20] = "";
    int client, visitor;
    struct iovec parts[2] = { { "ab", 2 }, { "cdef", 4 } }, rooms[2] = { { a, 3 }, { b, 3 } };
    struct msghdr message = { .msg_iov = parts, .msg_iovlen = 2 };

    new_pair(&client, &visitor);
    CALL(sendmsg(client, &message, 0));
    message.msg_iov = rooms;
    message.msg_controllen = 0;
    message.msg_name = piece;
    message.msg_namelen = sizeof piece;
    message.msg_flags = 1234;
    CALL(recvmsg(visitor, &message, MSG_WAITALL));
    SAY("%s %s, name %d, flags %d", a, b, (int)message.msg_namelen, message.msg_flags);
    CALL(writev(client, parts, 2));
    CALL(readv(visitor, rooms, 2));
    SAY("%s %s", a, b);
    message.msg_iovlen = 100000;
    CALL(sendmsg(client, &message, 0));
    CALL(recvmsg(client, &message, 0));

    /* Looking ahead. */
    CALL(send(client, "peek me", 7, 0));
    MUST(poll(&(struct pollfd){ .fd = visitor, .events = POLLIN }, 1, 5000) == 1);
    CALL(recv(visitor, piece, 2, MSG_PEEK));
    CALL(recv(visitor, piece, 5, MSG_PEEK));
    SAY("%.5s", piece);
    CALL(recv(visitor, piece, 1, 0));
    CALL(recv(visitor, piece, 20, MSG_PEEK));
    SAY("%.6s, poll %s", piece, poll_text(visitor, POLLIN, 0));
    CALL(recv(visitor, piece, 20, 0));
    SAY("%.6s, poll %s", piece, poll_text(visitor, POLLIN, 0));
    CALL(recv(visitor, piece, 20, MSG_PEEK | MSG_DONTWAIT));
    CALL(send(client, "12", 2, 0));
    CALL(recv(visitor, piece, 2, MSG_PEEK | MSG_WAITALL));
    CALL(send(client, "3456", 4, 0));
    CALL(recv(visitor, piece, 6, MSG_WAITALL));
    SAY("%.6s", piece);

    /* Two numbers of one. */
    const int twin = dup(client);

    MUST(close(client) == 0);
    CALL(send(twin, "twin", 4, 0));
    CALL(recv(visitor, piece, 4, MSG_PEEK));

    const int other = dup(visitor);

    CALL(recv(other, piece, 20, 0));
    MUST(close(other) == 0);

    /* Ends one way. */
    CALL(shutdown(twin, 77));
    CALL(send(twin, "rest", 4, 0));
    CALL(shutdown(twin, SHUT_WR));
    CALL(shutdown(twin, SHUT_WR));
    CALL(send(twin, "x", 1, MSG_NOSIGNAL));
    CALL(recv(visitor, piece, 20, MSG_WAITALL));
    CALL(recv(visitor, piece, 20, 0));
    SAY("the end: %s", poll_text(visitor, POLLIN, 0));
    CALL(send(visitor, "answer", 6, 0));
    CALL(recv(twin, piece, 20, 0));
    CALL(shutdown(twin, SHUT_RD));
    CALL(recv(twin, piece, 20, 0));
    SAY("no more: %s", poll_text(twin, POLLIN, 0));
    close_all(twin, visitor);
}

static uint8_t byte_at(size_t i, int side)
{
    return (uint8_t)(i * 31 + i / 251 + (size_t)side);
}

/* Both send as much as there is room for, and receive what there is, at once. */
static void both_ways(void)
{
    enum { TOTAL = 1024 * 1024 };
    static uint8_t piece[16384];
    size_t sent[2] = { 0 }, received[2] = { 0 };
    int pair[2], wrong = 0;

    new_pair(&pair[0], &pair[1]);
    for (int i = 0; i < 2; i++)
        MUST(fcntl(pair[i], F_SETFL, O_NONBLOCK) == 0);
    while (received[0] < TOTAL || received[1] < TOTAL) {
        struct pollfd all[2];

        for (int i = 0; i < 2; i++)
            all[i] = (struct pollfd){ .fd = pair[i], .events = (short)(POLLIN | (sent[i] < TOTAL ? POLLOUT : 0)) };
        MUST(poll(all, 2, 10000) > 0);
        for (int i = 0; i < 2; i++) {
            if (all[i].revents & POLLIN) {
                const ssize_t got = recv(pair[i], piece, sizeof piece, 0);

                MUST(got > 0);
                for (ssize_t at = 0; at < got; at++)
                    wrong += piece[at] != byte_at(received[i] + (size_t)at, !i);
                received[i] += (size_t)got;
            }
            if (all[i].revents & POLLOUT) {
                size_t size = TOTAL - sent[i] < sizeof piece ? TOTAL - sent[i] : sizeof piece;

                for (size_t at = 0; at < size; at++)
                    piece[at] = byte_at(sent[i] + at, i);

                const ssize_t part = send(pair[i], piece, size, 0);

                MUST(part > 0 || errno == EAGAIN);
                sent[i] += part > 0 ? (size_t)part : 0;
            }
        }
    }
    SAY("both ways: %zu and %zu, wrong: %d", received[0], received[1], wrong);
    close_all(pair[0], pair[1]);
}

/* ---- Options ---- */

static const char *option_text(int number, int level, int name)
{
    static char text[40];
    int value[4] = { -7, -7, -7, -7 };
    socklen_t size = sizeof value;

    if (getsockopt(number, level, name, value, &size) < 0)
        return error_name();
    snprintf(text, sizeof text, "%d, size %d", value[0], (int)size);
    return text;
}

static void options(void)
{
    static const struct {
        int level, name;
        const char *text;
    } flags[] = {
        { SOL_SOCKET, SO_REUSEADDR, "reuse" }, { SOL_SOCKET, SO_KEEPALIVE, "keepalive" },
        { SOL_SOCKET, SO_BROADCAST, "broadcast" }, { SOL_SOCKET, SO_OOBINLINE, "inline" },
        { SOL_SOCKET, SO_DONTROUTE, "route" }, { IPPROTO_TCP, TCP_NODELAY, "no delay" },
    };
    const int on = 5, off = 0;
    int client, visitor;
    struct linger linger = { 1, 3 };
    struct timeval limit = { 1, 500000 };
    socklen_t size;
    const int alone = new_socket();

    new_pair(&client, &visitor);
    for (size_t i = 0; i < sizeof flags / sizeof flags[0]; i++)
        for (int j = 0; j < 2; j++) {
            const int number = j ? client : alone;

            SAY("%s: %s", flags[i].text, option_text(number, flags[i].level, flags[i].name));
            CALL(setsockopt(number, flags[i].level, flags[i].name, &on, sizeof on));
            SAY("%s: %s", flags[i].text, option_text(number, flags[i].level, flags[i].name));
            if (j) {
                CALL(setsockopt(number, flags[i].level, flags[i].name, &off, sizeof off));
                SAY("%s: %s", flags[i].text, option_text(number, flags[i].level, flags[i].name));
            }
        }
    SAY("type: %s", option_text(alone, SOL_SOCKET, SO_TYPE));
    SAY("error: %s", option_text(alone, SOL_SOCKET, SO_ERROR));
    SAY("accepts: %s", option_text(alone, SOL_SOCKET, SO_ACCEPTCONN));
    SAY("least: %s", option_text(alone, SOL_SOCKET, SO_RCVLOWAT));
    MUST(listen(alone, 1) == 0);
    SAY("accepts: %s", option_text(alone, SOL_SOCKET, SO_ACCEPTCONN));
    SAY("unknown: %s", option_text(alone, SOL_SOCKET, 12345));
    SAY("unknown: %s", option_text(alone, IPPROTO_TCP, 12345));
    CALL(setsockopt(alone, SOL_SOCKET, 12345, &on, sizeof on));
    CALL(setsockopt(alone, SOL_SOCKET, SO_ERROR, &on, sizeof on));
    CALL(setsockopt(alone, SOL_SOCKET, SO_KEEPALIVE, &on, 2));
    CALL(setsockopt(alone, SOL_SOCKET, SO_RCVBUF, &(int){ 8192 }, sizeof(int)));
    SAY("its memory isn't 0: %d", atoi(option_text(alone, SOL_SOCKET, SO_RCVBUF)) > 0);

    CALL(setsockopt(alone, SOL_SOCKET, SO_LINGER, &linger, sizeof linger));
    linger = (struct linger){ 0 };
    size = sizeof linger;
    CALL(getsockopt(alone, SOL_SOCKET, SO_LINGER, &linger, &size));
    SAY("linger %d %d, size %d", linger.l_onoff, linger.l_linger, (int)size);
    CALL(setsockopt(alone, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit));
    limit = (struct timeval){ 0 };
    size = sizeof limit;
    CALL(getsockopt(alone, SOL_SOCKET, SO_RCVTIMEO, &limit, &size));
    SAY("limit %d %d, whole: %d", (int)limit.tv_sec, (int)limit.tv_usec, size == sizeof limit);
    limit.tv_usec = 1000000;
    CALL(setsockopt(alone, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof limit));
    CALL(setsockopt(alone, SOL_SOCKET, SO_SNDTIMEO, &limit, 3));
    CALL(setsockopt(0, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof limit));
    CALL(getsockopt(0, SOL_SOCKET, SO_TYPE, &limit, &size));
    MUST(close(alone) == 0);
    close_all(client, visitor);
}

static int64_t now_ms(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec * INT64_C(1000) + now.tv_nsec / 1000000;
}

/* A limit of 100 ms, in all that waits. */
static void limits(void)
{
    static char much[65536];
    const struct timeval limit = { 0, 100000 };
    const int least = 3;
    char piece[10];
    uint16_t port;
    const int server = new_server(&port);
    int client, visitor;
    ssize_t part;
    int64_t start = now_ms();

    MUST(setsockopt(server, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit) == 0);
    CALL(accept(server, NULL, NULL));
    SAY("it waited: %d", now_ms() - start >= 95);
    new_pair(&client, &visitor);
    MUST(setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit) == 0);
    MUST(setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof limit) == 0);
    start = now_ms();
    CALL(recv(client, piece, 1, 0));
    CALL(read(client, piece, 1));
    SAY("they waited: %d", now_ms() - start >= 190);
    CALL(send(visitor, "ab", 2, 0));
    CALL(recv(client, piece, 5, MSG_WAITALL));
    do
        part = send(client, much, sizeof much, 0);
    while (part > 0);
    SAY("full: %zd %s", part, error_name());

    /* At least three bytes. */
    MUST(setsockopt(client, SOL_SOCKET, SO_RCVLOWAT, &least, sizeof least) == 0);
    CALL(send(visitor, "ab", 2, 0));
    CALL(send(visitor, "cd", 2, 0));
    CALL(recv(client, piece, 10, 0));
    close_all(client, visitor);
    MUST(close(server) == 0);
}

/* ---- Signals ---- */

static volatile int signals, connects_to;
static volatile int late_client = -1;

static void count_signal(int number)
{
    (void)number;
    signals = signals + 1;
}

/* The second time somebody comes. */
static void connect_later(int number)
{
    (void)number;
    signals = signals + 1;
    if (signals == 2) {
        late_client = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
        connect_to(late_client, (uint16_t)connects_to);
    }
}

static void on_signal(int number, void (*function)(int), int flags)
{
    struct sigaction action = { .sa_handler = function, .sa_flags = flags };

    sigemptyset(&action.sa_mask);
    MUST(sigaction(number, &action, NULL) == 0);
}

static void with_signals(void)
{
    const struct itimerval twice = { .it_value.tv_usec = 50000, .it_interval.tv_usec = 50000 }, none = { 0 };
    char piece[10];
    uint16_t port;
    const int server = new_server(&port);
    int client, visitor, turns = 0;
    ssize_t part;

    signals = 0;
    on_signal(SIGPIPE, count_signal, 0);
    new_pair(&client, &visitor);
    MUST(shutdown(client, SHUT_WR) == 0);
    CALL(send(client, "x", 1, 0));
    SAY("signals: %d", signals);
    CALL(write(client, "x", 1));
    SAY("signals: %d", signals);
    CALL(send(client, "x", 1, MSG_NOSIGNAL));
    SAY("signals: %d", signals);
    close_all(client, visitor);

    /* The other side has gone: the first may still be sent. */
    new_pair(&client, &visitor);
    MUST(close(visitor) == 0);
    CALL(recv(client, piece, 1, 0));
    while ((part = send(client, "x", 1, 0)) == 1 && turns++ < 200)
        sleep_for(10);
    SAY("gone: %zd %s, signals: %d", part, error_name(), signals);
    MUST(close(client) == 0);
    on_signal(SIGPIPE, SIG_DFL, 0);

    /* It went without reading all. */
    new_pair(&client, &visitor);
    MUST(send(client, "unread", 6, 0) == 6);
    MUST(poll(&(struct pollfd){ .fd = visitor, .events = POLLIN }, 1, 5000) == 1 && close(visitor) == 0);
    CALL_OURS("0", recv(client, piece, 1, 0)); /* our drivers never reset it for that; Linux: ECONNRESET */
    CALL(recv(client, piece, 1, 0));
    SAY("error: %s", option_text(client, SOL_SOCKET, SO_ERROR));
    MUST(close(client) == 0);

    /* In a wait. */
    signals = 0;
    on_signal(SIGALRM, count_signal, 0);
    MUST(setitimer(ITIMER_REAL, &twice, NULL) == 0);
    CALL(accept(server, NULL, NULL));
    new_pair(&client, &visitor);
    CALL(recv(client, piece, 1, 0));
    CALL(read(client, piece, 1));
    close_all(client, visitor);
    MUST(setitimer(ITIMER_REAL, &none, NULL) == 0);
    signals = 0;
    connects_to = port;
    on_signal(SIGALRM, connect_later, SA_RESTART);
    MUST(setitimer(ITIMER_REAL, &twice, NULL) == 0);
    visitor = accept(server, NULL, NULL);
    MUST(setitimer(ITIMER_REAL, &none, NULL) == 0);
    SAY("goes on: %d, signals: %d", visitor >= 0, signals);
    on_signal(SIGALRM, SIG_DFL, 0);
    close_all(late_client, visitor);
    MUST(close(server) == 0);
}

/* ---- Threads ---- */

typedef struct {
    int number, error;
    ssize_t result;
} Job;

static void *receive_in_thread(void *data)
{
    Job *job = data;
    char byte;

    job->result = recv(job->number, &byte, 1, 0);
    job->error = errno;
    return NULL;
}

static void *accept_in_thread(void *data)
{
    Job *job = data;

    job->result = accept(job->number, NULL, NULL);
    job->error = errno;
    return NULL;
}

/* Starts it, and gives it time to wait. */
static pthread_t start_job(void *(*run)(void *), Job *job)
{
    pthread_t thread;

    MUST(pthread_create(&thread, NULL, run, job) == 0);
    sleep_for(50);
    return thread;
}

static const char *job_text(pthread_t thread, const Job *job)
{
    void *end;

    MUST(pthread_join(thread, &end) == 0);
    if (end == PTHREAD_CANCELED)
        return "cancelled";
    errno = job->error;
    return job->result < 0 ? error_name() : job->result == 0 ? "0" : "something";
}

static void with_threads(void)
{
    uint16_t port;
    const int server = new_server(&port);
    int client, visitor;
    pthread_t thread;
    Job job;

    new_pair(&client, &visitor);
    job = (Job){ .number = client };
    thread = start_job(receive_in_thread, &job);
    CALL(send(visitor, "x", 1, 0));
    SAY("received: %s", job_text(thread, &job));
    thread = start_job(receive_in_thread, &job);
    MUST(pthread_cancel(thread) == 0);
    SAY("recv: %s", job_text(thread, &job));
    thread = start_job(receive_in_thread, &job);
    CALL(shutdown(client, SHUT_RDWR));
    SAY("after shutdown: %s", job_text(thread, &job));
    CALL(send(client, "x", 1, MSG_NOSIGNAL));
    CALL(recv(visitor, &job, 1, 0));
    close_all(client, visitor);

    job = (Job){ .number = server };
    thread = start_job(accept_in_thread, &job);
    MUST(pthread_cancel(thread) == 0);
    SAY("accept: %s", job_text(thread, &job));
    thread = start_job(accept_in_thread, &job);
    CALL(shutdown(server, SHUT_RDWR));
    SAY("accept: %s", job_text(thread, &job));
    MUST(close(server) == 0);
}

/* ---- Children ---- */

static pid_t start_with(int input, int output, int given, const char *word)
{
    char *args[] = { CHILD, (char *)word, NULL };
    posix_spawn_file_actions_t actions;
    pid_t child;

    MUST(posix_spawn_file_actions_init(&actions) == 0);
    if (input >= 0)
        MUST(posix_spawn_file_actions_adddup2(&actions, input, 0) == 0);
    if (output >= 0)
        MUST(posix_spawn_file_actions_adddup2(&actions, output, 1) == 0);
    if (given >= 0)
        MUST(posix_spawn_file_actions_adddup2(&actions, given, GIVEN) == 0);
    MUST(posix_spawn(&child, CHILD, &actions, NULL, args, NULL) == 0);
    posix_spawn_file_actions_destroy(&actions);
    return child;
}

/* What was sent comes back, and then the end. */
static void check_echo(int client)
{
    char piece[20] = "";

    CALL(send(client, "through it", 10, 0));
    CALL(recv(client, piece, 10, MSG_WAITALL));
    SAY("%s", piece);
    CALL(shutdown(client, SHUT_WR));
    CALL(recv(client, piece, 10, 0));
    MUST(close(client) == 0);
}

static void with_children(void)
{
    static const char *const words[] = { "cat", "turns" };
    char line[200] = "";
    uint16_t port;
    int client, visitor;
    pid_t child;

    /* As its input and output, also after exec. */
    for (int i = 0; i < 2; i++) {
        new_pair(&client, &visitor);
        child = start_with(visitor, visitor, -1, words[i]);
        MUST(close(visitor) == 0);
        check_echo(client);
        SAY("%s", end_of(child));
    }

    /* It tells what it sees of a connection, and ends it. */
    new_pair(&client, &visitor);
    child = start_with(-1, -1, visitor, "looks");
    MUST(close(visitor) == 0);
    MUST(send(client, "one", 3, 0) == 3);
    CALL(recv(client, line, sizeof line - 1, MSG_WAITALL) > 0);
    SAY("%s", line);
    SAY("%s", end_of(child));
    MUST(close(client) == 0);

    /* A server, which the child serves. */
    const int server = new_server(&port);

    child = start_with(-1, -1, server, "serves");
    client = new_socket();
    MUST(connect_to(client, port) == 0);
    check_echo(client);
    SAY("%s", end_of(child));
    MUST(close(server) == 0);
}

static int echo(int number)
{
    char piece[20];
    ssize_t got;

    while ((got = recv(number, piece, sizeof piece, 0)) > 0)
        if (send(number, piece, (size_t)got, 0) != got)
            return 2;
    return got < 0;
}

static int look(void)
{
    struct sockaddr_in there;
    socklen_t size = sizeof there;
    struct stat info;
    char piece[4] = "", line[200];
    const int peer = getpeername(GIVEN, (struct sockaddr *)&there, &size);
    const int kind = fstat(GIVEN, &info) == 0 && S_ISSOCK(info.st_mode);

    recv(GIVEN, piece, 1, MSG_PEEK);
    recv(GIVEN, piece, 3, MSG_WAITALL);
    snprintf(line, sizeof line, "peer %d, %s; a socket: %d; \"%s\"; type %s; then", peer,
             peer == 0 ? address_text(&there) : "", kind, piece, option_text(GIVEN, SOL_SOCKET, SO_TYPE));
    send(GIVEN, line, strlen(line), 0);
    strcpy(line, " by shutdown");
    return write(GIVEN, line, strlen(line)) != (ssize_t)strlen(line) || shutdown(GIVEN, SHUT_WR) != 0;
}

static int child_works(int count, char **args)
{
    const char *word = count > 1 ? args[1] : "";

    if (strcmp(word, "turns") == 0) {
        execl(CHILD, CHILD, "cat", NULL);
        return 3;
    }
    if (strcmp(word, "looks") == 0)
        return look();
    if (strcmp(word, "serves") == 0)
        return echo(accept(GIVEN, NULL, NULL));
    return child_acts(count, args);
}

/* ---- Only ours ---- */

#ifndef ON_LINUX

/* How fast 127.0.0.1 is. Another thread sends. */
enum { MEASURED = 2 * 1024 * 1024 };

static uint8_t moved[32768];

static void *send_all_posix(void *data)
{
    for (size_t left = MEASURED; left > 0; left -= sizeof moved)
        MUST(send(*(int *)data, moved, sizeof moved, 0) == sizeof moved);
    return NULL;
}

static void *send_all_base2h(void *data)
{
    for (size_t left = MEASURED; left > 0; left -= sizeof moved)
        MUST(b2h_network_send(data, moved, sizeof moved, NULL, FOREVER) == OK);
    return NULL;
}

static void report(const char *what, int64_t start_ms)
{
    const int64_t took = now_ms() - start_ms;
    char line[80];

    snprintf(line, sizeof line, "%s: %d KB/s", what, (int)(MEASURED / 1024 * INT64_C(1000) / (took ? took : 1)));
    b2h_log(line);
}

static void measure(void)
{
    static uint8_t piece[32768];
    B2hConnection *from, *to;
    B2hServer *server;
    pthread_t thread;
    int client, visitor;
    size_t total, got;
    int64_t start;

    for (int turn = 0; turn < 2; turn++) {
        new_pair(&client, &visitor);
        start = now_ms();
        MUST(pthread_create(&thread, NULL, send_all_posix, &client) == 0);
        for (total = 0; total < MEASURED; total += got) {
            const ssize_t part = recv(visitor, piece, sizeof piece, 0);

            MUST(part > 0);
            got = (size_t)part;
        }
        report("send and recv", start);
        MUST(pthread_join(thread, NULL) == 0);
        close_all(client, visitor);

        uint16_t port;

        do { /* b2h_network_serve needs a number: one that was free a moment ago */
            const int free_one = new_socket();

            MUST(bind_to(free_one, 0) == 0);
            port = port_of(free_one);
            MUST(close(free_one) == 0);
        } while (b2h_network_serve("127.0.0.1", port, &server) != OK);
        MUST(b2h_network_connect("127.0.0.1", port, &from, 5000) == OK);
        MUST(b2h_network_visitor(server, &to, 5000) == OK);
        start = now_ms();
        MUST(pthread_create(&thread, NULL, send_all_base2h, from) == 0);
        for (total = 0; total < MEASURED; total += got)
            MUST(b2h_network_receive(to, piece, sizeof piece, &got, FOREVER) == OK);
        report("b2h_network", start);
        MUST(pthread_join(thread, NULL) == 0);
        b2h_network_close(from);
        b2h_network_close(to);
        b2h_network_serve_end(server);
    }
}

/* Those of this program, by its number in their names: "p7-3". But the visitors have names of the kernel. */
static bool remove_entries(void)
{
    static const char folder[] = "/net/tcp/connections";
    char start[20], path[120];
    DIR *all = opendir(folder);
    struct dirent *one;
    bool removed = false;

    MUST(all);
    snprintf(start, sizeof start, "p%d-", (int)getpid());
    while ((one = readdir(all)))
        if (strncmp(one->d_name, start, strlen(start)) == 0) {
            snprintf(path, sizeof path, "%s/%s", folder, one->d_name);
            MUST(res2h_remove(path) == OK);
            removed = true;
        }
    closedir(all);
    return removed;
}

static void other_cases(void)
{
    int client, visitor, many[40], count = 0, error = 0;
    socklen_t size = sizeof error;
    char piece;

    /* A lost connection tells why once, and is then at its end. */
    new_pair(&client, &visitor);
    MUST(close(visitor) == 0 && send(client, "x", 1, 0) == 1);
    for (int i = 0; i < 500 && !error; i++) {
        sleep_for(10);
        MUST(getsockopt(client, SOL_SOCKET, SO_ERROR, &error, &size) == 0);
    }
    MUST(error == ECONNRESET);
    MUST(getsockopt(client, SOL_SOCKET, SO_ERROR, &error, &size) == 0 && error == 0);
    MUST(recv(client, &piece, 1, 0) == 0);
    MUST(send(client, "x", 1, MSG_NOSIGNAL) == -1 && errno == EPIPE);
    MUST(close(client) == 0);

    /* Somebody removes the entries. */
    new_pair(&client, &visitor);
    MUST(remove_entries());
    MUST(recv(client, &piece, 1, 0) == -1 && errno == ECONNRESET);
    MUST(recv(client, &piece, 1, 0) == 0);
    MUST(shutdown(client, SHUT_WR) == -1 && errno == ENOTCONN);
    close_all(client, visitor);

    /* More than the computer has. */
    while (count < 40) {
        many[count] = new_socket();
        if (bind_to(many[count++], 0) < 0)
            break;
    }
    MUST(count < 40 && errno == ENOBUFS);
    while (count > 0)
        MUST(close(many[--count]) == 0);
    new_pair(&client, &visitor);
    close_all(client, visitor);
}

#endif

int main(int count, char **args)
{
    const int as_child = child_works(count, args);

    if (as_child >= 0)
        return as_child;
#ifndef ON_LINUX
    if (count > 1 && strcmp(args[1], "M") == 0) {
        measure();
        return 0;
    }
    if (count > 1 && strcmp(args[1], "o") == 0) {
        other_cases();
        return 0;
    }
#endif
    compare_begin();
    children_begin();
    names();
    texts();
    connections();
    without_waiting();
    pieces();
    both_ways();
    options();
    limits();
    with_signals();
    with_threads();
    with_children();
    children_end();
    SAY("the next number: %d", new_socket());
    return compare_end();
}
