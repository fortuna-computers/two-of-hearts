/* Sockets of UDP in posix.1, and the names of the network, compared with Linux: posix-compare.h. All at 127.0.0.1, which
 * needs no network. The ports are of the system's choice, and never in a line. */
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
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
#define ITSELF "/tmp/posix-udp.prog"
#include "posix-udp-linux.h"
#endif
#include "posix-compare.h"
#include "posix-children.h"

#define GIVEN 20 /* the number that a child gets */
#define LARGEST 65507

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

static int connect_nowhere(int number)
{
    return connect(number, &(struct sockaddr){ .sa_family = AF_UNSPEC }, sizeof(struct sockaddr));
}

static ssize_t send_to(int number, uint16_t port, const void *from, size_t size)
{
    const struct sockaddr_in address = local(port);

    return sendto(number, from, size, 0, (const struct sockaddr *)&address, sizeof address);
}

static int new_socket(void)
{
    const int number = socket(AF_INET, SOCK_DGRAM, 0);

    MUST(number >= 0);
    return number;
}

/* With a port of its own. */
static int new_bound(uint16_t *port)
{
    const int number = new_socket();

    MUST(bind_to(number, 0) == 0);
    *port = port_of(number);
    return number;
}

static void close_all(int first, int second)
{
    MUST(close(first) == 0 && close(second) == 0);
}

static int64_t now_ms(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec * INT64_C(1000) + now.tv_nsec / 1000000;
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

static const char *own_text(int number)
{
    struct sockaddr_in address;
    socklen_t size = sizeof address;

    MUST(getsockname(number, (struct sockaddr *)&address, &size) == 0);
    return address_text(&address);
}

/* ---- Sockets ---- */

static void sockets(void)
{
    struct sockaddr_in address = local(0);
    socklen_t size = sizeof address;
    struct stat info;
    char piece[20] = "";
    uint16_t port;
    const int first = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP), second = new_socket();
    int value;

    CALL(socket(AF_INET, SOCK_DGRAM, IPPROTO_TCP));
    CALL(recv(first, piece, 1, MSG_DONTWAIT));
    CALL(send(first, "x", 1, 0));
    CALL(getpeername(first, (struct sockaddr *)&address, &size));
    CALL(shutdown(first, SHUT_RD));
    CALL(listen(first, 1));
    CALL(accept(first, NULL, NULL));
    SAY("at first: %s", own_text(second));
    CALL(fstat(second, &info));
    SAY("%o", info.st_mode);
    CALL(bind_to(second, 0));
    SAY("bound: %s", own_text(second));
    CALL(bind_to(second, 0));
    port = port_of(second);

    const int third = new_socket();

    CALL(bind_to(third, port));
    address.sin_addr.s_addr = inet_addr("192.0.2.1"); /* of nobody */
    CALL(bind(third, (struct sockaddr *)&address, sizeof address));
    CALL(send_to(third, port, "hello", 5)); /* gets a port */
    SAY("by itself: %s", own_text(third));
    CALL(bind_to(third, 0));
    size = sizeof address;
    CALL(recvfrom(second, piece, sizeof piece, 0, (struct sockaddr *)&address, &size));
    SAY("%s, size %d, \"%s\", its port: %d", address_text(&address), (int)size, piece,
        ntohs(address.sin_port) == port_of(third));
    CALL(sendto(second, "back", 4, 0, (struct sockaddr *)&address, size));
    memset(piece, 0, sizeof piece);
    CALL(read(third, piece, sizeof piece));
    SAY("\"%s\"", piece);

    address = local(0);
    CALL(sendto(third, "x", 1, 0, (struct sockaddr *)&address, sizeof address)); /* port 0 */
    CALL(sendto(third, "x", 1, 0, (struct sockaddr *)&address, 3));
    address.sin_family = AF_INET6;
    CALL(sendto(third, "x", 1, 0, (struct sockaddr *)&address, sizeof address));
    address = local(port);
    address.sin_addr.s_addr = htonl(INADDR_ANY); /* this computer */
    CALL(sendto(third, "any", 3, 0, (struct sockaddr *)&address, sizeof address));
    CALL(recv(second, piece, sizeof piece, 0));
    CALL(sendto(third, "x", 1, MSG_OOB, (struct sockaddr *)&address, sizeof address));
    CALL(lseek(third, 0, SEEK_CUR));

    size = sizeof value;
    CALL(getsockopt(third, SOL_SOCKET, SO_TYPE, &value, &size));
    SAY("type: %d", value == SOCK_DGRAM);
    CALL(getsockopt(third, SOL_SOCKET, SO_ERROR, &value, &size));
    SAY("error: %d", value);
    value = 1;
    CALL(setsockopt(third, SOL_SOCKET, SO_BROADCAST, &value, sizeof value));
    CALL(setsockopt(third, SOL_SOCKET, SO_KEEPALIVE, &value, sizeof value));
    CALL(setsockopt(third, IPPROTO_TCP, TCP_NODELAY, &value, sizeof value));
    /* Groups aren't there. */
    CALL_OURS("-1 ENOPROTOOPT", setsockopt(third, IPPROTO_IP, IP_ADD_MEMBERSHIP,
                                           &(struct ip_mreq){ .imr_multiaddr.s_addr = inet_addr("224.0.0.251"),
                                                              .imr_interface.s_addr = htonl(INADDR_LOOPBACK) },
                                           sizeof(struct ip_mreq)));
    close_all(first, second);
    MUST(close(third) == 0);
}

/* ---- Messages ---- */

static uint8_t byte_at(size_t i)
{
    return (uint8_t)(i * 31 + i / 251);
}

static void messages(void)
{
    static uint8_t large[LARGEST + 1];
    char a[4] = "", b[4] = "", piece[20] = "";
    struct iovec parts[2] = { { "ab", 2 }, { "cdef", 4 } }, rooms[2] = { { a, 3 }, { b, 2 } };
    struct sockaddr_in to, from;
    struct msghdr message = { .msg_iov = parts, .msg_iovlen = 2, .msg_name = &to, .msg_namelen = sizeof to };
    uint16_t port;
    const int receiver = new_bound(&port), sender = new_socket();
    int wrong = 0;

    /* Each is whole, in its order. */
    CALL(send_to(sender, port, "one", 3));
    CALL(send_to(sender, port, "", 0));
    CALL(send_to(sender, port, "three", 5));
    CALL(recv(receiver, piece, sizeof piece, 0));
    CALL(recv(receiver, piece, sizeof piece, 0));
    CALL(recv(receiver, piece, sizeof piece, 0));
    SAY("%.5s", piece);
    CALL(recv(receiver, piece, sizeof piece, MSG_DONTWAIT));

    /* Cut. */
    memset(piece, '.', 10);
    CALL(send_to(sender, port, "longer", 6));
    CALL(send_to(sender, port, "next", 4));
    CALL(recv(receiver, piece, 3, 0));
    SAY("%.10s", piece);
    CALL(recv(receiver, piece, sizeof piece, 0));
    CALL(send_to(sender, port, "longer", 6));
    CALL(recv(receiver, piece, 2, MSG_TRUNC));
    CALL(send_to(sender, port, "longer", 6));
    CALL(recv(receiver, piece, 0, 0));
    CALL(recv(receiver, piece, sizeof piece, MSG_DONTWAIT));
    CALL(send_to(sender, port, "longer", 6));
    CALL(read(receiver, piece, 0)); /* which doesn't look */
    CALL(read(receiver, piece, 4));
    CALL(recv(receiver, piece, sizeof piece, MSG_DONTWAIT));

    /* Looking ahead. */
    CALL(send_to(sender, port, "peek me", 7));
    CALL(send_to(sender, port, "after", 5));
    CALL(recv(receiver, piece, 2, MSG_PEEK));
    CALL(recv(receiver, NULL, 0, MSG_PEEK | MSG_TRUNC));
    SAY("poll %s", poll_text(receiver, POLLIN | POLLOUT, 0));
    CALL(recv(receiver, piece, sizeof piece, MSG_WAITALL));
    SAY("%.7s", piece);
    CALL(recv(receiver, piece, sizeof piece, 0));

    /* In parts. */
    to = local(port);
    CALL(sendmsg(sender, &message, 0));
    message = (struct msghdr){ .msg_iov = rooms, .msg_iovlen = 2, .msg_name = &from, .msg_namelen = sizeof from,
                               .msg_flags = 1234 };
    CALL(recvmsg(receiver, &message, 0));
    SAY("%s %.2s, name %d, cut: %d", a, b, (int)message.msg_namelen, (message.msg_flags & MSG_TRUNC) != 0);
    SAY("%s, its port: %d", address_text(&from), ntohs(from.sin_port) == port_of(sender));
    MUST(send_to(sender, port, "1234", 4) == 4);
    CALL(recvmsg(receiver, &message, 0));
    SAY("%.3s %.1s, cut: %d", a, b, (message.msg_flags & MSG_TRUNC) != 0);
    MUST(send_to(sender, port, "1234567", 7) == 7);
    CALL(recvmsg(receiver, &message, MSG_TRUNC));
    message.msg_iovlen = 100000;
    CALL(sendmsg(sender, &message, 0));

    /* The largest. */
    for (size_t i = 0; i < LARGEST; i++)
        large[i] = byte_at(i);
    CALL(send_to(sender, port, large, LARGEST + 1));
    CALL(send_to(sender, port, large, LARGEST));
    memset(large, 0, sizeof large);
    CALL(recv(receiver, large, sizeof large, 0));
    for (size_t i = 0; i < LARGEST; i++)
        wrong += large[i] != byte_at(i);
    SAY("wrong: %d", wrong);
    CALL(send_to(sender, port, large, 1473)); /* and the first that doesn't fit in a packet */
    CALL(recv(receiver, large, sizeof large, 0));
    close_all(receiver, sender);
}

/* To more addresses than the library keeps open, each several times. */
static void many_addresses(void)
{
    enum { MANY = 7 };
    int all[MANY], right = 0;
    uint16_t ports[MANY];
    const int sender = new_socket();

    for (int i = 0; i < MANY; i++)
        all[i] = new_bound(&ports[i]);
    for (int turn = 0; turn < 3; turn++)
        for (int i = 0; i < MANY; i++) {
            const char text[2] = { (char)('a' + turn), (char)('0' + i) };
            const int to = turn == 1 ? MANY - 1 - i : i;
            char got[4];

            MUST(send_to(sender, ports[to], text, 2) == 2);
            right += recv(all[to], got, sizeof got, 0) == 2 && memcmp(got, text, 2) == 0;
        }
    SAY("right: %d", right);
    for (int i = 0; i < MANY; i++)
        MUST(close(all[i]) == 0);
    MUST(close(sender) == 0);
}

/* ---- connect ---- */

static void connected(void)
{
    char piece[20] = "";
    struct sockaddr_in address;
    socklen_t size = sizeof address;
    uint16_t port, client_port;
    const int server = new_bound(&port), client = new_socket(), stranger = new_socket();

    CALL(connect_to(client, port));
    SAY("connected: %s", own_text(client));
    client_port = port_of(client);
    CALL(getpeername(client, (struct sockaddr *)&address, &size));
    SAY("%s, the server's: %d", address_text(&address), ntohs(address.sin_port) == port);
    CALL(send(client, "question", 8, 0));
    CALL(write(client, "", 0)); /* an empty message */
    CALL(recv(server, piece, sizeof piece, 0));
    CALL(recv(server, piece, sizeof piece, 0));
    CALL(send_to(stranger, client_port, "not for you", 11));
    SAY("a stranger's: %s", poll_text(client, POLLIN | POLLOUT, 50));
    CALL(recv(client, piece, sizeof piece, MSG_DONTWAIT));
    CALL(send_to(stranger, client_port, "nor this", 8));
    CALL(send_to(server, client_port, "answer", 6));
    SAY("the server's: %s", poll_text(client, POLLIN, 1000));
    CALL(recv(client, piece, sizeof piece, 0));
    SAY("%.6s", piece);

    fd_set set;

    FD_ZERO(&set);
    FD_SET(client, &set);
    CALL(send_to(stranger, client_port, "no", 2));
    CALL(select(client + 1, &set, NULL, NULL, &(struct timeval){ .tv_usec = 50000 }));

    /* To another, and back. */
    uint16_t other_port;
    const int free_one = new_bound(&other_port), other = new_socket();

    MUST(close(free_one) == 0 && bind_to(other, other_port) == 0); /* one that it names stays after connect is undone */
    CALL(send_to(client, other_port, "aside", 5));
    CALL(recv(other, piece, sizeof piece, 0));
    CALL(connect_to(client, other_port));
    CALL(send(client, "x", 1, 0));
    CALL(recv(other, piece, sizeof piece, MSG_DONTWAIT));
    SAY("the same port: %d", port_of(client) == client_port);

    /* Undone: without bind the port goes too. */
    CALL(connect_nowhere(client));
    SAY("undone: %s", own_text(client));
    CALL(send(client, "x", 1, 0));
    CALL(getpeername(client, (struct sockaddr *)&address, &size));
    CALL(connect_to(other, port));
    CALL(connect_nowhere(other));
    SAY("bound: %s, the same port: %d", own_text(other), port_of(other) == other_port);
    CALL(send_to(stranger, other_port, "again", 5));
    CALL(recv(other, piece, sizeof piece, 0));
    CALL(connect(other, (struct sockaddr *)&address, 3));
    CALL(connect_nowhere(stranger));

    /* Ends. */
    CALL(connect_to(client, port));
    CALL(shutdown(client, SHUT_WR));
    CALL(send(client, "x", 1, 0)); /* without a signal */
    CALL(send_to(server, port_of(client), "late", 4));
    CALL(recv(client, piece, sizeof piece, 0));
    CALL(shutdown(client, SHUT_RD));
    CALL(recv(client, piece, sizeof piece, 0));
    CALL(recv(client, piece, sizeof piece, MSG_DONTWAIT));
    SAY("ended: %s", poll_text(client, POLLIN, 0));
    close_all(client, other);
    close_all(server, stranger);
}

/* ---- Waiting ---- */

static volatile int signals;

static void count_signal(int number)
{
    (void)number;
    signals = signals + 1;
}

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

static pthread_t start_job(Job *job)
{
    pthread_t thread;

    MUST(pthread_create(&thread, NULL, receive_in_thread, job) == 0);
    nanosleep(&(struct timespec){ .tv_nsec = 50000000 }, NULL);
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

static void waiting(void)
{
    const struct timeval limit = { 0, 100000 };
    const struct itimerval soon = { .it_value.tv_usec = 50000 };
    struct sigaction action = { .sa_handler = count_signal };
    char piece[10];
    uint16_t port;
    const int receiver = new_bound(&port), sender = new_socket();
    int64_t start = now_ms();
    Job job = { .number = receiver };
    pthread_t thread;

    SAY("poll: %s", poll_text(receiver, POLLIN | POLLOUT, 0));
    SAY("poll of a new one: %s", poll_text(sender, POLLIN | POLLOUT, 0));
    SAY("poll: %s", poll_text(receiver, POLLIN, 50));
    SAY("it waited: %d", now_ms() - start >= 45);
    MUST(setsockopt(receiver, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit) == 0);
    start = now_ms();
    CALL(recv(receiver, piece, 1, 0));
    SAY("it waited: %d", now_ms() - start >= 95);
    MUST(setsockopt(receiver, SOL_SOCKET, SO_RCVTIMEO, &(struct timeval){ 0 }, sizeof limit) == 0);
    MUST(fcntl(receiver, F_SETFL, O_NONBLOCK) == 0);
    CALL(read(receiver, piece, 1));
    MUST(fcntl(receiver, F_SETFL, 0) == 0);

    sigemptyset(&action.sa_mask);
    MUST(sigaction(SIGALRM, &action, NULL) == 0 && setitimer(ITIMER_REAL, &soon, NULL) == 0);
    CALL(recv(receiver, piece, 1, 0));
    SAY("signals: %d", signals);
    signal(SIGALRM, SIG_DFL);

    thread = start_job(&job);
    CALL(send_to(sender, port, "x", 1));
    SAY("received: %s", job_text(thread, &job));
    thread = start_job(&job);
    MUST(pthread_cancel(thread) == 0);
    SAY("recv: %s", job_text(thread, &job));
    MUST(connect_to(receiver, port_of(sender)) == 0);
    thread = start_job(&job);
    CALL(shutdown(receiver, SHUT_RDWR));
    SAY("after shutdown: %s", job_text(thread, &job));
    close_all(receiver, sender);
}

/* ---- Children ---- */

/* What comes goes back to who sent it, once. */
static int answer_once(void)
{
    struct sockaddr_in sender;
    socklen_t size = sizeof sender;
    char piece[20];
    struct stat info;
    const ssize_t got = recvfrom(GIVEN, piece, sizeof piece, 0, (struct sockaddr *)&sender, &size);

    if (got < 0 || fstat(GIVEN, &info) < 0 || !S_ISSOCK(info.st_mode))
        return 1;
    return sendto(GIVEN, piece, (size_t)got, 0, (struct sockaddr *)&sender, size) != got;
}

static void with_children(void)
{
    char *args[] = { CHILD, "answers", NULL }, piece[20] = "";
    posix_spawn_file_actions_t actions;
    uint16_t port;
    const int server = new_bound(&port), client = new_socket();
    pid_t child;

    MUST(posix_spawn_file_actions_init(&actions) == 0);
    MUST(posix_spawn_file_actions_adddup2(&actions, server, GIVEN) == 0);
    MUST(posix_spawn(&child, CHILD, &actions, NULL, args, NULL) == 0);
    posix_spawn_file_actions_destroy(&actions);
    MUST(connect_to(client, port) == 0);
    CALL(send(client, "through it", 10, 0));
    CALL(recv(client, piece, sizeof piece, 0));
    SAY("%s", piece);
    SAY("%s", end_of(child));
    close_all(server, client);
}

/* ---- Names ---- */

static const char *family_error(int error)
{
    switch (error) {
#define NAME(e) case e: return #e
    NAME(EAI_BADFLAGS); NAME(EAI_NONAME); NAME(EAI_AGAIN); NAME(EAI_FAIL); NAME(EAI_FAMILY); NAME(EAI_SOCKTYPE);
    NAME(EAI_SERVICE); NAME(EAI_MEMORY); NAME(EAI_SYSTEM); NAME(EAI_OVERFLOW);
#undef NAME
    default: return error == 0 ? "0" : "another";
    }
}

/* All the results in one line, or the error. */
static const char *results_of(const char *name, const char *service, int flags, int family, int type, int protocol)
{
    static char text[240];
    const struct addrinfo hints = { .ai_flags = flags, .ai_family = family, .ai_socktype = type,
                                    .ai_protocol = protocol };
    struct addrinfo *list;
    const int error = getaddrinfo(name, service, &hints, &list);

    if (error)
        return family_error(error);
    text[0] = '\0';
    for (const struct addrinfo *one = list; one; one = one->ai_next) {
        const struct sockaddr_in *address = (const struct sockaddr_in *)one->ai_addr;
        const size_t used = strlen(text);

        snprintf(text + used, sizeof text - used, "[%d %d %d size %d: %d %s %d%s%s]", one->ai_family, one->ai_socktype,
                 one->ai_protocol, (int)one->ai_addrlen, address->sin_family, inet_ntoa(address->sin_addr),
                 ntohs(address->sin_port), one->ai_canonname ? " " : "", one->ai_canonname ? one->ai_canonname : "");
    }
    freeaddrinfo(list);
    return text;
}

#define FOUND(...) SAY("%s: %s", #__VA_ARGS__, results_of(__VA_ARGS__))
#define FOUND_OURS(ours, ...) SAY_OURS(#__VA_ARGS__ ": " ours, "%s: %s", #__VA_ARGS__, results_of(__VA_ARGS__))

static void addresses_of_names(void)
{
    FOUND("10.1.2.3", "80", 0, AF_INET, SOCK_STREAM, 0);
    FOUND("10.1.2.3", "80", 0, AF_UNSPEC, SOCK_DGRAM, 0);
    FOUND("10.1.2.3", NULL, 0, AF_INET, SOCK_STREAM, IPPROTO_TCP);
    FOUND("10.1.2.3", "80", 0, AF_INET, 0, IPPROTO_UDP);
    FOUND("10.258", "80", 0, AF_INET, SOCK_STREAM, 0);
    FOUND("10.1.2.3", "80", AI_NUMERICHOST | AI_NUMERICSERV, AF_INET, SOCK_STREAM, 0);
    FOUND("10.1.2.3", "80", AI_CANONNAME, AF_INET, SOCK_STREAM, 0);
    FOUND("localhost", "80", 0, AF_INET, SOCK_STREAM, 0);
    FOUND("localhost", "http", 0, AF_INET, SOCK_STREAM, 0);
    FOUND("localhost", "domain", 0, AF_INET, SOCK_DGRAM, 0);
    FOUND(NULL, "80", 0, AF_INET, SOCK_STREAM, 0);
    FOUND(NULL, "80", AI_PASSIVE, AF_INET, SOCK_STREAM, 0);
    FOUND("10.1.2.3", "80", AI_PASSIVE, AF_INET, SOCK_STREAM, 0);

    FOUND(NULL, NULL, 0, AF_INET, SOCK_STREAM, 0);
    FOUND("localhost", "80", AI_NUMERICHOST, AF_INET, SOCK_STREAM, 0);
    FOUND("10.1.2.3", "http", AI_NUMERICSERV, AF_INET, SOCK_STREAM, 0);
    FOUND("10.1.2.3", "no-such-service", 0, AF_INET, SOCK_STREAM, 0);
    FOUND("10.1.2.3", "80", 1 << 20, AF_INET, SOCK_STREAM, 0);
    FOUND(NULL, "80", AI_CANONNAME, AF_INET, SOCK_STREAM, 0);
    FOUND("10.1.2.3", "80", 0, 77, SOCK_STREAM, 0);
    FOUND("10.1.2.3", "80", 0, AF_INET, SOCK_STREAM, IPPROTO_UDP);
    FOUND("10.1.2.3", "80", 0, AF_INET, 77, 0);
    /* Of IPv6 and of SOCK_RAW there are no sockets. */
    FOUND_OURS("EAI_FAMILY", "::1", "80", 0, AF_INET6, SOCK_STREAM, 0);
    FOUND_OURS("EAI_NONAME", "::1", "80", 0, AF_INET, SOCK_STREAM, 0);
    FOUND_OURS("EAI_SOCKTYPE", "10.1.2.3", "80", 0, AF_INET, SOCK_RAW, 0);
    FOUND_OURS("[2 1 6 size 16: 2 10.1.2.3 80][2 2 17 size 16: 2 10.1.2.3 80]", "10.1.2.3", "80", 0, AF_INET, 0, 0);
    FOUND_OURS("EAI_SERVICE", "10.1.2.3", "70000", 0, AF_INET, SOCK_STREAM, 0); /* in Linux another port */
}

static const char *name_of(const char *address, uint16_t port, int flags, socklen_t host_size, socklen_t service_size)
{
    static char text[200];
    char host[100] = "-", service[40] = "-";
    struct sockaddr_in given = local(port);

    MUST(inet_pton(AF_INET, address, &given.sin_addr) == 1);

    const int error = getnameinfo((struct sockaddr *)&given, sizeof given, host_size ? host : NULL, host_size,
                                  service_size ? service : NULL, service_size, flags);

    if (error)
        return family_error(error);
    snprintf(text, sizeof text, "%s %s", host, service);
    return text;
}

#define NAMED(...) SAY("%s: %s", #__VA_ARGS__, name_of(__VA_ARGS__))

static void names_of_addresses(void)
{
    struct sockaddr_in address = local(1);
    char host[4];

    NAMED("127.0.0.1", 80, NI_NUMERICHOST | NI_NUMERICSERV, 100, 40);
    NAMED("127.0.0.1", 80, NI_NUMERICHOST, 100, 40);
    NAMED("127.0.0.1", 53, NI_NUMERICHOST | NI_DGRAM, 100, 40);
    NAMED("10.1.2.3", 65432, NI_NUMERICHOST, 100, 40);
    NAMED("10.1.2.3", 80, NI_NUMERICHOST, 100, 0);
    NAMED("10.1.2.3", 80, 0, 0, 40);
    NAMED("10.1.2.3", 80, NI_NUMERICHOST, 0, 0);
    NAMED("10.1.2.3", 80, NI_NUMERICHOST, 8, 0);
    NAMED("10.1.2.3", 80, NI_NUMERICHOST, 9, 0);
    NAMED("10.1.2.3", 80, NI_NUMERICHOST | NI_NUMERICSERV, 0, 2);
    NAMED("10.1.2.3", 80, NI_NUMERICHOST | NI_NAMEREQD, 100, 0);
    NAMED("10.1.2.3", 80, 1 << 20, 100, 0);
    SAY("%s", family_error(getnameinfo((struct sockaddr *)&address, 4, host, sizeof host, NULL, 0, 0)));
    address.sin_family = 77;
    SAY("%s", family_error(getnameinfo((struct sockaddr *)&address, sizeof address, host, sizeof host, NULL, 0, 0)));
}

static const char *host_text(const struct hostent *host)
{
    static char text[200];

    if (!host)
        return "nothing";
    snprintf(text, sizeof text, "%s, %d other names, family %d, length %d:", host->h_name,
             host->h_aliases[0] ? 1 : 0, host->h_addrtype, host->h_length);
    for (char **one = host->h_addr_list; *one; one++) {
        struct in_addr address;

        memcpy(&address, *one, sizeof address);
        strcat(strcat(text, " "), inet_ntoa(address));
    }
    return text;
}

static void old_names(void)
{
    struct hostent host, *result;
    char memory[200];
    int error = 0;

    SAY("%s", host_text(gethostbyname("10.1.2.3")));
    CALL(gethostbyname_r("10.1.2.3", &host, memory, sizeof memory, &result, &error));
    SAY("%s", host_text(result));
    CALL(gethostbyname_r("10.1.2.3", &host, memory, 10, &result, &error) == ERANGE);
    SAY("%s", result ? "something" : "nothing");
    SAY("http: %d", ntohs(getservbyname("http", "tcp")->s_port));
    SAY("%s", getservbyname("no-such-service", NULL) ? "something" : "nothing");
    SAY("%s", getservbyname("http", "nothing") ? "something" : "nothing");
    SAY("%s", getservbyport(htons(53), "udp")->s_name);
    SAY("%s %s", getservbyport(htons(22), "tcp")->s_name, getservbyport(htons(22), "tcp")->s_proto);
    SAY("udp: %d", getprotobyname("udp")->p_proto);
    SAY("%s", getprotobynumber(6)->p_name);
    SAY("%s", getprotobyname("no-such-protocol") ? "something" : "nothing");
    CALL(if_nametoindex("no-such-one"));
    SAY("%s", error_name());
    SAY("%s", if_indextoname(9999, memory) ? "something" : error_name());
}

/* ---- Only ours ---- */

#ifndef ON_LINUX

static void *ask_h_errno(void *data)
{
    *(int *)data = h_errno;
    return NULL;
}

/* With the false network of test/kernel/posix-udp-fake.c, where Ethernet is connected. */
static void with_network(void)
{
    struct ifaddrs *all;
    struct if_nameindex *names = if_nameindex();
    struct hostent *host;
    struct sockaddr_in address = { .sin_family = AF_INET, .sin_port = htons(53) };
    socklen_t size = sizeof address;
    char name[IF_NAMESIZE], piece[10];
    pthread_t thread;
    int other = -1;
    const int number = new_socket();

    MUST(strcmp(results_of("one", "80", 0, AF_INET, SOCK_STREAM, 0), "[2 1 6 size 16: 2 10.0.0.1 80]") == 0);
    MUST(strcmp(results_of("two", "ntp", 0, AF_UNSPEC, SOCK_DGRAM, 0),
                "[2 2 17 size 16: 2 10.0.0.2 123][2 2 17 size 16: 2 10.0.0.1 123]") == 0);
    MUST(strcmp(results_of("two", "1", AI_CANONNAME, AF_INET, SOCK_STREAM, 0),
                "[2 1 6 size 16: 2 10.0.0.2 1 two][2 1 6 size 16: 2 10.0.0.1 1]") == 0);
    /* Only its IPv4 addresses. */
    MUST(strcmp(results_of("mixed", "1", 0, AF_UNSPEC, SOCK_STREAM, 0),
                "[2 1 6 size 16: 2 10.0.0.2 1][2 1 6 size 16: 2 10.0.0.3 1]") == 0);
    MUST(strcmp(results_of("none", "1", 0, AF_INET, SOCK_STREAM, 0), "EAI_NONAME") == 0);
    MUST(strcmp(results_of("missing", "1", 0, AF_INET, SOCK_STREAM, 0), "EAI_NONAME") == 0);
    MUST(strcmp(results_of("a/b", "1", 0, AF_INET, SOCK_STREAM, 0), "EAI_NONAME") == 0);
    MUST(strcmp(results_of("", "1", 0, AF_INET, SOCK_STREAM, 0), "EAI_NONAME") == 0);

    host = gethostbyname("two");
    MUST(strcmp(host_text(host), "two, 0 other names, family 2, length 4: 10.0.0.2 10.0.0.1") == 0);
    MUST(!gethostbyname("missing") && h_errno == HOST_NOT_FOUND);
    MUST(pthread_create(&thread, NULL, ask_h_errno, &other) == 0 && pthread_join(thread, NULL) == 0 && other == 0);
    MUST(!gethostbyname2("one", AF_INET6) && h_errno == NO_DATA);

    MUST(strcmp(name_of("10.0.0.1", 80, 0, 100, 40), "one.example.com http") == 0);
    MUST(strcmp(name_of("10.0.0.2", 80, 0, 100, 0), "10.0.0.2 -") == 0);
    MUST(strcmp(name_of("10.0.0.2", 80, NI_NAMEREQD, 100, 0), "EAI_NONAME") == 0);
    host = gethostbyaddr(&(struct in_addr){ inet_addr("10.0.0.1") }, 4, AF_INET);
    MUST(host && strcmp(host->h_name, "one.example.com") == 0);

    /* Interfaces. */
    MUST(if_nametoindex("ethernet") == 1 && if_nametoindex("wifi") == 2);
    MUST(if_indextoname(2, name) == name && strcmp(name, "wifi") == 0);
    MUST(names && names[0].if_index == 1 && strcmp(names[0].if_name, "ethernet") == 0 && names[1].if_index == 2 &&
         names[2].if_index == 0 && !names[2].if_name);
    if_freenameindex(names);
    MUST(getifaddrs(&all) == 0 && all && all->ifa_next && !all->ifa_next->ifa_next);
    MUST(strcmp(all->ifa_name, "ethernet") == 0 && all->ifa_flags == (IFF_UP | IFF_RUNNING | IFF_BROADCAST));
    MUST(((struct sockaddr_in *)all->ifa_addr)->sin_addr.s_addr == inet_addr("10.0.0.100"));
    MUST(((struct sockaddr_in *)all->ifa_netmask)->sin_addr.s_addr == inet_addr("255.255.255.0"));
    MUST(((struct sockaddr_in *)all->ifa_broadaddr)->sin_addr.s_addr == inet_addr("10.0.0.255"));
    MUST(strcmp(all->ifa_next->ifa_name, "wifi") == 0 && !all->ifa_next->ifa_addr);
    freeifaddrs(all);

    /* The own address toward another computer, and everybody in the network. */
    address.sin_addr.s_addr = inet_addr("192.0.2.9");
    MUST(connect(number, (struct sockaddr *)&address, sizeof address) == 0);
    MUST(getsockname(number, (struct sockaddr *)&address, &size) == 0);
    MUST(address.sin_addr.s_addr == inet_addr("10.0.0.100"));
    address = (struct sockaddr_in){ .sin_family = AF_INET, .sin_port = htons(7), .sin_addr.s_addr = INADDR_BROADCAST };
    MUST(sendto(number, "all", 3, 0, (struct sockaddr *)&address, sizeof address) == 3);
    MUST(recv(number, piece, sizeof piece, MSG_DONTWAIT) == -1 && errno == EAGAIN);
    MUST(close(number) == 0);
}

/* The network has no room, until the test says so after this has told that it waits. */
static void without_room(void)
{
    struct sockaddr_in address = { .sin_family = AF_INET, .sin_port = htons(7),
                                   .sin_addr.s_addr = inet_addr("10.0.0.1") };
    const struct timeval limit = { 0, 50000 };
    const int number = new_socket();
    Stream *told;

    MUST(strcmp(poll_text(number, POLLOUT, 0), "1 write") == 0);
    MUST(connect(number, (struct sockaddr *)&address, sizeof address) == 0);
    MUST(send(number, "x", 1, MSG_DONTWAIT) == -1 && errno == EAGAIN);
    MUST(strcmp(poll_text(number, POLLOUT, 50), "0") == 0);
    MUST(setsockopt(number, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof limit) == 0);
    MUST(send(number, "x", 1, 0) == -1 && errno == EAGAIN);
    MUST(setsockopt(number, SOL_SOCKET, SO_SNDTIMEO, &(struct timeval){ 0 }, sizeof limit) == 0);
    MUST(res2h_stream_open("/shared/go", OPEN_WRITE, &told, 0) == OK);
    MUST(res2h_stream_write(told, "!", 1, NULL, 1000) == OK && res2h_stream_close(told) == OK);
    MUST(strcmp(poll_text(number, POLLOUT, 5000), "1 write") == 0);
    MUST(send(number, "x", 1, 0) == 1);
    MUST(close(number) == 0);
}

static void without_network(void)
{
    MUST(strcmp(results_of("one", "1", 0, AF_INET, SOCK_STREAM, 0), "EAI_AGAIN") == 0);
    MUST(!gethostbyname("one") && h_errno == TRY_AGAIN);
    MUST(strcmp(results_of("localhost", "1", 0, AF_UNSPEC, SOCK_STREAM, 0), "[2 1 6 size 16: 2 127.0.0.1 1]") == 0);
}

/* Somebody removes the entry of a socket. */
static void removed(void)
{
    char path[80], piece;
    uint16_t port;
    const int number = new_bound(&port);
    Res2hInfo info = { .path = path, .path_size = sizeof path };

    MUST(res2h_info(HANDLE(descriptor_stream(number)), &info) == OK);
    *strrchr(path, '/') = '\0';
    MUST(res2h_remove(path) == OK);
    MUST(recv(number, &piece, 1, 0) == -1 && errno == ECONNRESET);
    MUST(send_to(number, 9, "x", 1) == -1 && errno == ECONNRESET);
    MUST(strcmp(poll_text(number, POLLIN | POLLOUT, 0), "1 read write") == 0);
    MUST(close(number) == 0);
}

static void other_cases(void)
{
    struct servent *service;
    int count = 0;

    removed();
    while ((service = getservent())) {
        struct servent *same = getservbyport(service->s_port, service->s_proto);

        count++;
        MUST(same && same->s_port == service->s_port);
    }
    MUST(count > 20 && !getservent());
    setservent(0);
    MUST(getservent() && getprotoent() && !gethostent() && !getnetent() && !getnetbyname("x"));
    MUST(strcmp(gai_strerror(EAI_NONAME), "Name does not resolve") == 0);
    MUST(strcmp(hstrerror(TRY_AGAIN), "Try again") == 0);
    MUST(strcmp(host_text(gethostbyname("localhost")), "localhost, 0 other names, family 2, length 4: 127.0.0.1") == 0);
    MUST(strcmp(name_of("127.0.0.1", 1, 0, 100, 0), "localhost -") == 0);

    /* All the results, from the second on. */
    struct addrinfo *list;

    MUST(getaddrinfo("127.0.0.1", "1", NULL, &list) == 0 && list->ai_next);
    freeaddrinfo(list->ai_next);
    list->ai_next = NULL;
    freeaddrinfo(list);
}

#endif

int main(int count, char **args)
{
    const char *word = count > 1 ? args[1] : "";

    if (strcmp(word, "answers") == 0)
        return answer_once();
#ifndef ON_LINUX
    static void (*const ours[])(void) = { ['n'] = with_network, ['r'] = without_room, ['f'] = without_network,
                                          ['o'] = other_cases };

    if (*word) {
        ours[(int)*word]();
        return 0;
    }
#endif
    compare_begin();
    children_begin();
    sockets();
    messages();
    many_addresses();
    connected();
    waiting();
    with_children();
    addresses_of_names();
    names_of_addresses();
    old_names();
    children_end();
    SAY("the next number: %d", new_socket());
    return compare_end();
}
