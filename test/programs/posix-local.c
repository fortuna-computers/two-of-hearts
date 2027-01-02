/* Local sockets and named pipes in posix.1, compared with Linux: posix-compare.h. */
#include <dirent.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>

#ifndef ON_LINUX
#define ITSELF "/tmp/posix-local.prog"
#include "posix-local-linux.h"
#endif
#include "posix-compare.h"
#include "posix-children.h"

#define GIVEN 20 /* the number that a child gets */
#define MUCH (1024 * 1024)

static void sleep_for(int ms)
{
    nanosleep(&(struct timespec){ .tv_sec = ms / 1000, .tv_nsec = ms % 1000 * 1000000L }, NULL);
}

static socklen_t address_of(struct sockaddr_un *address, const char *path)
{
    *address = (struct sockaddr_un){ .sun_family = AF_UNIX };
    strcpy(address->sun_path, path);
    return (socklen_t)(offsetof(struct sockaddr_un, sun_path) + strlen(path) + 1);
}

static int bind_to(int number, const char *path)
{
    struct sockaddr_un address;
    const socklen_t size = address_of(&address, path);

    return bind(number, (struct sockaddr *)&address, size);
}

static int connect_to(int number, const char *path)
{
    struct sockaddr_un address;
    const socklen_t size = address_of(&address, path);

    return connect(number, (struct sockaddr *)&address, size);
}

static ssize_t send_to(int number, const char *text, const char *path)
{
    struct sockaddr_un address;
    const socklen_t size = address_of(&address, path);

    return sendto(number, text, strlen(text), 0, (struct sockaddr *)&address, size);
}

static int new_socket(int type)
{
    const int number = socket(AF_UNIX, type, 0);

    MUST(number >= 0);
    return number;
}

static int new_server(const char *path)
{
    const int server = new_socket(SOCK_STREAM);

    MUST(bind_to(server, path) == 0 && listen(server, 5) == 0);
    return server;
}

static void close_all(int first, int second)
{
    MUST(close(first) == 0 && close(second) == 0);
}

static const char *address_text(const struct sockaddr_un *address, socklen_t size)
{
    static char text[200];

    snprintf(text, sizeof text, "size %d, family %d, \"%s\"", (int)size, size >= 2 ? address->sun_family : -1,
             size > 2 ? address->sun_path : "");
    return text;
}

typedef int AskName(int, struct sockaddr *restrict, socklen_t *restrict);

static const char *name_text(AskName *ask, int number)
{
    struct sockaddr_un address = { 0 };
    socklen_t size = sizeof address;

    return ask(number, (struct sockaddr *)&address, &size) < 0 ? error_name() : address_text(&address, size);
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

static const char *type_text(const char *path, bool follow)
{
    struct stat info;

    if ((follow ? stat : lstat)(path, &info) < 0)
        return error_name();
    return S_ISSOCK(info.st_mode) ? "socket" : S_ISFIFO(info.st_mode) ? "pipe" : S_ISLNK(info.st_mode) ? "link" : "other";
}

static const char *listed_type(const char *name)
{
    DIR *all = opendir(".");
    struct dirent *one;
    const char *text = "not there";

    MUST(all);
    while ((one = readdir(all)))
        if (strcmp(one->d_name, name) == 0)
            text = one->d_type == DT_SOCK ? "socket" : one->d_type == DT_FIFO ? "pipe" : one->d_type == DT_LNK ? "link" : "other";
    closedir(all);
    return text;
}

static const char *read_text(int number)
{
    static char text[100];
    const ssize_t got = read(number, text, sizeof text - 1);

    if (got < 0)
        return error_name();
    text[got] = '\0';
    return got ? text : "the end";
}

/* ---- Names of sockets ---- */

static void socket_names(void)
{
    struct sockaddr_un address;
    socklen_t size;
    struct stat info;
    char target[20];
    const int first = new_socket(SOCK_STREAM), second = new_socket(SOCK_STREAM);

    CALL(close(socket(AF_UNIX, SOCK_STREAM, PF_UNIX)));
    CALL(socket(AF_UNIX, SOCK_STREAM, 77));
    CALL(socket(AF_UNIX, 77, 0));
    CALL_OURS("-1 EPROTONOSUPPORT", socket(AF_UNIX, SOCK_SEQPACKET, 0) < 0 ? -1 : close(second + 1)); /* not needed yet */

    SAY("%s", name_text(getsockname, first));
    SAY("%s", name_text(getpeername, first));
    CALL(bind_to(first, "none/server"));
    CALL(bind(first, (struct sockaddr *)&address, 1));
    size = address_of(&address, "server");
    CALL(bind(first, (struct sockaddr *)&address, sizeof address + 1));
    address.sun_family = AF_INET;
    CALL(bind(first, (struct sockaddr *)&address, size));
    address_of(&address, "");

    const int chosen = new_socket(SOCK_STREAM);

    CALL_OURS("-1 EINVAL", bind(chosen, (struct sockaddr *)&address, 2)); /* a name of Linux's own choice */
    CALL_OURS("-1 EINVAL", bind(chosen, (struct sockaddr *)&address, 10)); /* and one that begins with a zero */
    MUST(close(chosen) == 0);
    CALL(listen(first, 1));
    CALL(bind_to(first, "server"));
    SAY("%s", name_text(getsockname, first));
    CALL(bind_to(first, "other"));
    CALL(access("other", F_OK));
    CALL(bind_to(second, "server"));
    size = address_of(&address, "without a zero");
    CALL(bind(second, (struct sockaddr *)&address, size - 1));
    SAY("%s", name_text(getsockname, second));
    size = 5; /* cut */
    memset(&address, 0x55, sizeof address);
    CALL(getsockname(second, (struct sockaddr *)&address, &size));
    SAY("size %d, %c%c%c%c", (int)size, address.sun_path[0], address.sun_path[1], address.sun_path[2], address.sun_path[3]);

    SAY("%s, %s, %s", type_text("server", true), type_text("server", false), listed_type("server"));
    CALL(readlink("server", target, sizeof target));
    CALL(open("server", O_RDONLY));
    CALL(open("server", O_WRONLY | O_NONBLOCK));
    CALL(rmdir("server"));
    CALL(mkdir("server", 0755));
    CALL(access("server", R_OK | W_OK));
    CALL(fstat(first, &info));
    SAY("%o", info.st_mode & S_IFMT);
    MUST(symlink("server", "to-server") == 0);
    SAY("%s, %s", type_text("to-server", true), type_text("to-server", false));
    CALL(unlink("to-server"));
    SAY("%s", type_text("server", true));
    CALL(rename("server", "moved"));
    SAY("%s, %s", type_text("server", true), type_text("moved", true));
    CALL(listen(first, 1));

    const int client = new_socket(SOCK_STREAM);

    CALL(connect_to(client, "server"));
    CALL(connect_to(client, "moved"));
    CALL(close(client));
    CALL(unlink("moved"));
    CALL(unlink("moved"));
    CALL(unlink("without a zero"));
    close_all(first, second);

    /* After the server is gone its name stays, and is in the way. */
    const int third = new_server("server"), fourth = new_socket(SOCK_STREAM);

    MUST(close(third) == 0);
    SAY("%s, %s", type_text("server", true), type_text("server", false));
    CALL(connect_to(fourth, "server"));
    CALL(bind_to(fourth, "server"));
    CALL(unlink("server"));
    CALL(connect_to(fourth, "server"));
    CALL(bind_to(fourth, "server"));
    CALL(unlink("server"));
    MUST(close(fourth) == 0);
}

/* ---- Connections ---- */

static void *echo_one(void *data)
{
    char piece[100];
    const int visitor = accept(*(int *)data, NULL, NULL);
    ssize_t got;

    MUST(visitor >= 0);
    while ((got = read(visitor, piece, sizeof piece)) > 0)
        MUST(write(visitor, piece, (size_t)got) == got);
    MUST(got == 0 && close(visitor) == 0);
    return NULL;
}

static void *wait_for_visitor(void *data)
{
    const int visitor = accept(*(int *)data, NULL, NULL), error = errno;

    return (void *)(intptr_t)(visitor < 0 ? error : 0);
}

static void connections(void)
{
    struct sockaddr_un address;
    struct ucred other;
    socklen_t size = sizeof address;
    char piece[20] = "";
    const int server = new_server("server"), client = new_socket(SOCK_STREAM);

    make_text("file", "text", 0644);
    CALL(connect_to(client, "file"));
    CALL(connect_to(client, "none"));
    CALL(send(client, "x", 1, MSG_NOSIGNAL));
    CALL(send_to(client, "x", "server"));
    CALL(recv(client, piece, 1, 0));
    CALL(shutdown(client, 77));
    CALL(accept(client, NULL, NULL));
    CALL(connect_to(server, "server"));
    CALL(bind_to(client, "my client")); /* with a space */
    CALL(connect_to(client, "server"));
    CALL(connect_to(client, "server"));
    CALL(listen(client, 1));
    SAY("%s", poll_text(server, POLLIN, 0));
    CALL(send(client, "early", 5, 0)); /* nobody has accepted yet */
    CALL(recv(client, piece, 1, MSG_DONTWAIT));

    const int visitor = accept4(server, (struct sockaddr *)&address, &size, SOCK_CLOEXEC);

    SAY("%d, %s", visitor - client, address_text(&address, size));
    SAY("%s", name_text(getsockname, client));
    SAY("%s", name_text(getpeername, client));
    SAY("%s", name_text(getsockname, visitor));
    SAY("%s", name_text(getpeername, visitor));
    size = sizeof address;
    CALL(recvfrom(visitor, piece, sizeof piece, 0, (struct sockaddr *)&address, &size));
    SAY("%s, from %s", piece, address_text(&address, size));
    size = sizeof other;
    CALL(getsockopt(client, SOL_SOCKET, SO_PEERCRED, &other, &size));
    SAY("size %d, this program %d, the user %d", (int)size, other.pid == getpid(), other.uid == getuid());
    CALL(getsockopt(visitor, SOL_SOCKET, SO_PEERCRED, &other, &size));
    SAY("this program %d", other.pid == getpid());
    CALL(getsockopt(server, IPPROTO_TCP, 1, &other, &size));
    CALL(setsockopt(client, IPPROTO_TCP, 1, &size, sizeof size));
    CALL(send_to(client, "x", "server"));
    CALL(send(visitor, "and back", 8, 0));
    CALL(recv(client, piece, 3, MSG_PEEK));
    CALL(recv(client, piece, sizeof piece, 0));
    SAY("%.8s", piece);
    SAY("%s", poll_text(client, POLLIN | POLLOUT, 0));
    MUST(send(visitor, "x", 1, 0) == 1);
    SAY("%s", poll_text(client, POLLIN | POLLOUT, 0));
    MUST(recv(client, piece, 1, 0) == 1);
    CALL(lseek(client, 0, SEEK_CUR));
    CALL(isatty(client));
    SAY("%s, %s", type_text("my client", true), name_text(getpeername, server));

    /* The end, and what was sent before it. */
    CALL(write(client, "last", 4));
    CALL(shutdown(client, SHUT_WR));
    CALL(send(client, "x", 1, MSG_NOSIGNAL));
    SAY("%s", read_text(visitor));
    SAY("%s", read_text(visitor));
    CALL(write(visitor, "still", 5));
    SAY("%s", read_text(client));
    CALL(close(client));
    CALL(send(visitor, "x", 1, MSG_NOSIGNAL));
    SAY("%s", read_text(visitor));
    CALL(connect_to(server, "my client"));
    CALL(unlink("my client"));
    MUST(close(visitor) == 0);

    /* One that left before it was accepted. */
    const int early = new_socket(SOCK_STREAM);

    MUST(connect_to(early, "server") == 0 && write(early, "gone", 4) == 4 && close(early) == 0);

    const int late = accept(server, NULL, NULL);

    SAY("%s", read_text(late));
    SAY("%s", read_text(late));
    MUST(close(late) == 0);

    /* A server that is gone before it accepts. */
    const int waiting = new_socket(SOCK_STREAM);

    MUST(connect_to(waiting, "server") == 0);
    CALL(close(server));
    CALL_OURS("0", recv(waiting, piece, 1, 0)); /* the end; Linux: ECONNRESET */
    CALL(send(waiting, "x", 1, MSG_NOSIGNAL));
    MUST(close(waiting) == 0);

    /* A second one at the same path. */
    const int second = new_socket(SOCK_STREAM);

    CALL(bind_to(second, "server"));
    CALL(unlink("server"));
    CALL(bind_to(second, "server"));
    CALL(listen(second, 3));
    CALL(unlink("server")); /* who listens goes on, but nobody finds it */
    SAY("%s", type_text("server", true));
    MUST(close(second) == 0);

    /* A server and its clients, and who waits in accept when it is ended. */
    pthread_t thread;
    void *result;
    int third = new_server("server");
    const int talker = new_socket(SOCK_STREAM);

    MUST(pthread_create(&thread, NULL, echo_one, &third) == 0);
    CALL(connect_to(talker, "server"));
    CALL(write(talker, "one", 3));
    SAY("%s", read_text(talker));
    CALL(close(talker));
    MUST(pthread_join(thread, NULL) == 0);
    MUST(pthread_create(&thread, NULL, wait_for_visitor, &third) == 0);
    sleep_for(50);
    CALL(shutdown(third, SHUT_RDWR));
    MUST(pthread_join(thread, &result) == 0);
    errno = (int)(intptr_t)result;
    SAY("accept: %s", error_name());
    MUST(close(third) == 0);
    MUST(fcntl(third = new_server("another"), F_SETFL, O_NONBLOCK) == 0);
    CALL(accept(third, NULL, NULL));
    MUST(close(third) == 0);
    CALL(unlink("another"));
    CALL(unlink("server"));
    CALL(unlink("file"));
}

static volatile int pipe_signals;

static void count_signal(int number)
{
    (void)number;
    pipe_signals++;
}

static void pairs(void)
{
    int two[2] = { -1, -1 }, other[2];
    char piece[20] = "";
    socklen_t size;
    struct ucred program;

    CALL(socketpair(AF_INET, SOCK_STREAM, 0, two));
    CALL(socketpair(12345, SOCK_STREAM, 0, two));
    CALL(socketpair(AF_UNIX, 77, 0, two));
    CALL(socketpair(AF_UNIX, SOCK_STREAM, 77, two));
    CALL(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0, two));
    SAY("%d %d, %d %d", two[0], two[1], fcntl(two[1], F_GETFD), (fcntl(two[1], F_GETFL) & O_NONBLOCK) != 0);
    SAY("%s", name_text(getsockname, two[0]));
    SAY("%s", name_text(getpeername, two[0]));
    CALL(read(two[0], piece, 1));
    CALL(write(two[0], "there", 5));
    CALL(write(two[1], "back", 4));
    SAY("%s", read_text(two[1]));
    SAY("%s", read_text(two[0]));
    size = sizeof program;
    CALL(getsockopt(two[1], SOL_SOCKET, SO_PEERCRED, &program, &size));
    SAY("this program %d", program.pid == getpid());
    size = 20;
    struct sockaddr_un nobody;
    MUST(write(two[0], "x", 1) == 1);
    CALL(recvfrom(two[1], piece, 5, 0, (struct sockaddr *)&nobody, &size));
    SAY("size %d", (int)size);
    CALL(close(two[0]));
    SAY("%s", read_text(two[1]));
    signal(SIGPIPE, count_signal);
    CALL(write(two[1], "x", 1));
    SAY("%d signals", pipe_signals);
    signal(SIGPIPE, SIG_DFL);
    CALL(close(two[1]));

    /* Messages. */
    CALL(socketpair(AF_UNIX, SOCK_DGRAM, 0, other));
    CALL(write(other[0], "one", 3));
    CALL(write(other[0], "", 0));
    CALL(send(other[0], "three", 5, 0));
    SAY("%s", read_text(other[1]));
    CALL(recv(other[1], piece, 5, 0));
    CALL(recv(other[1], piece, 2, MSG_PEEK | MSG_TRUNC));
    CALL(recv(other[1], piece, 2, 0));
    CALL(recv(other[1], piece, 2, MSG_DONTWAIT));
    SAY("%s", poll_text(other[0], POLLIN | POLLOUT, 0));
    CALL(close(other[1]));
    CALL(write(other[0], "x", 1));
    CALL(write(other[0], "x", 1));
    CALL(close(other[0]));
}

/* ---- Much ---- */

static char pattern_at(size_t at)
{
    return (char)(at * 7 + at / 251);
}

static void *send_much(void *data)
{
    static char much[MUCH];

    for (size_t i = 0; i < MUCH; i++)
        much[i] = pattern_at(i);
    MUST(send(*(int *)data, much, MUCH, 0) == MUCH);
    return NULL;
}

static bool receive_much(int number)
{
    char piece[5000];

    for (size_t done = 0; done < MUCH;) {
        const ssize_t got = recv(number, piece, sizeof piece, 0);

        MUST(got > 0);
        for (ssize_t i = 0; i < got; i++)
            if (piece[i] != pattern_at(done + (size_t)i))
                return false;
        done += (size_t)got;
    }
    return true;
}

static void much_each_way(void)
{
    pthread_t thread;
    int server = new_server("server"), client = new_socket(SOCK_STREAM);

    MUST(connect_to(client, "server") == 0);
    MUST(pthread_create(&thread, NULL, send_much, &client) == 0); /* it also waits before it is accepted */
    sleep_for(20);

    int visitor = accept(server, NULL, NULL);

    SAY("there: %d", receive_much(visitor));
    MUST(pthread_join(thread, NULL) == 0);
    MUST(pthread_create(&thread, NULL, send_much, &visitor) == 0);
    SAY("back: %d", receive_much(client));
    MUST(pthread_join(thread, NULL) == 0);
    close_all(client, visitor);
    MUST(close(server) == 0 && unlink("server") == 0);
}

/* ---- Messages ---- */

static void messages(void)
{
    static char large[8193];
    struct sockaddr_un address;
    socklen_t size = sizeof address;
    char piece[20] = "";
    const int a = new_socket(SOCK_DGRAM), b = new_socket(SOCK_DGRAM), nameless = new_socket(SOCK_DGRAM),
              server = new_server("server");

    CALL(send(a, "x", 1, 0));
    CALL(recv(a, piece, 1, MSG_DONTWAIT));
    CALL(bind_to(a, "a"));
    CALL(bind_to(b, "b"));
    CALL(bind_to(nameless, "a"));
    SAY("%s, %s", type_text("a", true), name_text(getsockname, a));
    CALL(listen(a, 1));
    CALL(accept(a, NULL, NULL));
    CALL(send_to(a, "to b", "b"));
    CALL(send_to(nameless, "from nobody", "b"));
    CALL(send_to(a, "", "b"));
    CALL(send_to(a, "x", "none"));
    CALL(send_to(a, "x", "server"));
    CALL(connect_to(a, "server"));

    const int client = new_socket(SOCK_STREAM);

    CALL(connect_to(client, "a"));
    MUST(close(client) == 0);
    CALL(recvfrom(b, piece, sizeof piece, 0, (struct sockaddr *)&address, &size));
    SAY("%.4s, %s", piece, address_text(&address, size));
    size = sizeof address;
    CALL(recvfrom(b, piece, 4, 0, (struct sockaddr *)&address, &size));
    SAY("%.4s, size %d", piece, (int)size);

    struct iovec part = { piece, 3 };
    struct msghdr message = { .msg_iov = &part, .msg_iovlen = 1, .msg_name = &address, .msg_namelen = sizeof address };

    CALL(recvmsg(b, &message, 0)); /* the empty one */
    SAY("%s", address_text(&address, message.msg_namelen));
    MUST(send_to(a, "long", "b") == 4);
    message.msg_namelen = sizeof address;
    CALL(recvmsg(b, &message, 0));
    SAY("cut: %d", (message.msg_flags & MSG_TRUNC) != 0);

    CALL(connect_to(a, "b"));
    SAY("%s", name_text(getpeername, a));
    CALL(send(a, "1", 1, 0));
    CALL_OURS("2", send_to(nameless, "to", "a")); /* Linux: EPERM, since `a` is connected to another */
    CALL(send(a, large, 8192, 0));
    CALL_OURS("-1 EMSGSIZE", send(a, large, 8193, 0)); /* Linux: more than 200 KB */
    MUST(read(b, piece, 1) == 1 && read(b, large, sizeof large) == 8192);
    recv(a, piece, sizeof piece, MSG_DONTWAIT);
    address.sun_family = AF_UNSPEC;
    CALL(connect(a, (struct sockaddr *)&address, sizeof address.sun_family));
    CALL(send(a, "x", 1, 0));
    CALL(connect_to(a, "b"));
    CALL(close(b));
    CALL(send(a, "x", 1, 0));
    CALL(send_to(a, "x", "b"));
    CALL(unlink("b"));
    CALL(shutdown(a, SHUT_RDWR));
    CALL(recv(a, piece, 1, 0));
    CALL(send_to(a, "x", "a"));
    CALL(unlink("a"));
    close_all(a, nameless);
    MUST(close(server) == 0 && unlink("server") == 0);
}

/* ---- Named pipes ---- */

static volatile bool was_opened;

typedef struct {
    int flags, wait_ms;
    const char *text; /* to write; NULL: none */
} Opening;

static void *open_later(void *data)
{
    const Opening *opening = data;

    sleep_for(opening->wait_ms);

    const int number = open("pipe", opening->flags);

    MUST(number >= 0);
    was_opened = true;
    if (opening->text)
        MUST(write(number, opening->text, strlen(opening->text)) == (ssize_t)strlen(opening->text));
    sleep_for(opening->wait_ms / 2);
    MUST(close(number) == 0);
    return NULL;
}

static void *read_all(void *data)
{
    (void)data;

    const int number = open("pipe", O_RDONLY);
    char piece[500];
    size_t total = 0;
    ssize_t got;

    MUST(number >= 0);
    while ((got = read(number, piece, sizeof piece)) > 0)
        total += (size_t)got;
    MUST(got == 0 && close(number) == 0);
    return (void *)total;
}

static void interrupted(int number)
{
    (void)number;
}

static void named_pipes(void)
{
    struct stat by_path, open_one;
    char target[20];
    pthread_t thread;
    void *total;

    CALL(mkfifo("pipe", 0644));
    CALL(mkfifo("pipe", 0644));
    CALL(mkfifo("none/pipe", 0644));
    CALL(mkfifo("", 0644));
    CALL(mkfifo("other/", 0644));
    CALL(mknod("other", S_IFIFO | 0600, 0));
    CALL(mknod("other", S_IFIFO | 0600, 0));
    CALL_OURS("-1 EPERM", mknod("none", S_IFREG | 0600, 0)); /* open makes files */
    unlink("none");
    CALL(mknodat(AT_FDCWD, "third", S_IFIFO | 0600, 0));
    CALL(mkfifoat(AT_FDCWD, "third", 0600));
    CALL(unlink("third"));
    SAY("%s, %s, %s", type_text("pipe", true), type_text("pipe", false), listed_type("pipe"));
    CALL(readlink("pipe", target, sizeof target));
    CALL(rmdir("pipe"));
    CALL(access("pipe", R_OK | W_OK));
    CALL(access("pipe", X_OK));
    CALL(chmod("pipe", 0600));
    CALL(truncate("pipe", 0));
    CALL(open("pipe", O_RDONLY | O_DIRECTORY));
    CALL(open("pipe", O_RDONLY | O_CREAT | O_EXCL, 0644));
    CALL(open("pipe", O_WRONLY | O_NONBLOCK));

    /* Without waiting, to read: what comes, and the end. */
    const int reader = open("pipe", O_RDONLY | O_NONBLOCK | O_NOFOLLOW);

    SAY("%d", reader);
    SAY("%s", read_text(reader));

    const int writer = open("pipe", O_WRONLY | O_NONBLOCK);

    SAY("%d", writer);
    SAY("%s", read_text(reader));
    MUST(stat("pipe", &by_path) == 0);
    CALL(fstat(reader, &open_one));
    SAY("%o, the same: %d", open_one.st_mode & S_IFMT, by_path.st_ino == open_one.st_ino && by_path.st_dev == open_one.st_dev);
    CALL(write(reader, "x", 1));
    CALL(read(writer, target, 1));
    CALL(write(writer, "text", 4));
    SAY("%s", poll_text(reader, POLLIN, 0));
    SAY("%s", read_text(reader));
    SAY("%s", poll_text(reader, POLLIN, 0));
    SAY("%s", poll_text(writer, POLLOUT, 0));
    CALL(lseek(reader, 0, SEEK_CUR));
    MUST(write(writer, "last", 4) == 4 && close(writer) == 0);
    SAY("%s", read_text(reader));
    SAY("%s", read_text(reader));

    /* Another writer: it goes on. */
    const int second = open("pipe", O_WRONLY);

    SAY("%s", read_text(reader));
    MUST(write(second, "more", 4) == 4);
    SAY("%s", read_text(reader));
    MUST(close(reader) == 0);
    signal(SIGPIPE, count_signal);
    pipe_signals = 0;
    CALL(write(second, "x", 1));
    SAY("%d signals", pipe_signals);
    signal(SIGPIPE, SIG_DFL);
    MUST(close(second) == 0);

    /* For both, which Linux has too. */
    const int both = open("pipe", O_RDWR);

    CALL(write(both, "itself", 6));
    SAY("%s", read_text(both));
    SAY("%s", poll_text(both, POLLIN | POLLOUT, 0));

    const int other = open("pipe", O_WRONLY | O_NONBLOCK); /* `both` reads */

    MUST(other >= 0 && write(other, "one", 3) == 3 && close(other) == 0);
    SAY("%s", read_text(both));
    CALL(fcntl(both, F_GETFL) & O_ACCMODE);
    MUST(close(both) == 0);
    CALL(open("pipe", O_WRONLY | O_NONBLOCK));

    /* Each side waits for the other, three times, as the same pipe is used again. */
    for (int i = 0; i < 3; i++) {
        Opening writes = { O_WRONLY, 60, "from the thread" }, reads = { O_RDONLY, 60, NULL };
        int number;

        was_opened = false;
        MUST(pthread_create(&thread, NULL, open_later, &writes) == 0);
        number = open("pipe", O_RDONLY);
        sleep_for(10);
        SAY("waited for the writer: %d", was_opened);
        SAY("%s", read_text(number));
        SAY("%s", read_text(number));
        MUST(pthread_join(thread, NULL) == 0 && close(number) == 0);

        was_opened = false;
        MUST(pthread_create(&thread, NULL, open_later, &reads) == 0);
        number = open("pipe", O_WRONLY | O_CREAT | O_TRUNC, 0644); /* as a shell's > */
        sleep_for(10);
        SAY("waited for the reader: %d", was_opened);
        MUST(pthread_join(thread, NULL) == 0 && close(number) == 0);
    }

    /* A writer that only opens and closes still lets the reader go on. */
    for (int i = 0; i < 50; i++) {
        MUST(pthread_create(&thread, NULL, read_all, NULL) == 0);
        if (i % 2)
            sleep_for(i % 5);

        const int only_opens = open("pipe", O_WRONLY);

        MUST(only_opens >= 0);
        MUST(close(only_opens) == 0);
        MUST(pthread_join(thread, &total) == 0 && total == NULL);
    }

    /* By a FILE, and with the name gone while it is open. */
    MUST(pthread_create(&thread, NULL, read_all, NULL) == 0);

    FILE *file = fopen("pipe", "w");

    MUST(file);
    CALL(unlink("pipe"));
    SAY("%s", type_text("pipe", true));
    for (int i = 0; i < 2000; i++)
        MUST(fputs("0123456789", file) >= 0);
    CALL(fclose(file));
    MUST(pthread_join(thread, &total) == 0);
    SAY("%d bytes", (int)(intptr_t)total);

    /* A signal ends the wait. */
    struct sigaction action = { .sa_handler = interrupted };

    sigaction(SIGALRM, &action, NULL);
    alarm(1);
    CALL(open("other", O_RDONLY));

    /* A link of the program to one, and a new name. */
    MUST(symlink("other", "link") == 0);
    SAY("%s, %s", type_text("link", true), type_text("link", false));
    CALL(open("link", O_RDONLY | O_NOFOLLOW));
    CALL(unlink("link"));
    CALL(rename("other", "pipe"));
    SAY("%s, %s", type_text("other", true), type_text("pipe", true));
    CALL(unlink("pipe"));
}

static void *wait_in_open(void *data)
{
    (void)data;
    open("pipe", O_RDONLY);
    return NULL;
}

static void cancelled(void)
{
    pthread_t thread;
    void *result;

    MUST(mkfifo("pipe", 0644) == 0);
    MUST(pthread_create(&thread, NULL, wait_in_open, NULL) == 0);
    sleep_for(20);
    CALL(pthread_cancel(thread));
    CALL(pthread_join(thread, &result));
    SAY("cancelled: %d", result == PTHREAD_CANCELED);
    CALL(unlink("pipe"));
}

/* ---- With children ---- */

/* given: as GIVEN, and `both` as 0 and 1. Each can be -1. */
static pid_t start_with(int both, int given, const char *word, const char *more)
{
    char *args[] = { CHILD, (char *)word, (char *)more, NULL };
    posix_spawn_file_actions_t actions;
    pid_t child;

    MUST(posix_spawn_file_actions_init(&actions) == 0);
    if (both >= 0)
        MUST(posix_spawn_file_actions_adddup2(&actions, both, 0) == 0 &&
             posix_spawn_file_actions_adddup2(&actions, both, 1) == 0);
    if (given >= 0)
        MUST(posix_spawn_file_actions_adddup2(&actions, given, GIVEN) == 0);
    MUST(posix_spawn(&child, CHILD, &actions, NULL, args, environ) == 0);
    posix_spawn_file_actions_destroy(&actions);
    return child;
}

static int pair_of(int type, int *other)
{
    int two[2];

    MUST(socketpair(AF_UNIX, type | SOCK_CLOEXEC, 0, two) == 0);
    *other = two[1];
    return two[0];
}

static void with_children(void)
{
    struct ucred program;
    socklen_t size = sizeof program;
    int other, own = pair_of(SOCK_STREAM, &other);
    pid_t child = start_with(other, -1, "cat", NULL);

    /* As 0 and 1. */
    MUST(close(other) == 0);
    CALL(write(own, "through a child", 15));
    SAY("%s", read_text(own));
    CALL(shutdown(own, SHUT_WR));
    SAY("%s, %s", end_of(child), read_text(own));
    MUST(close(own) == 0);

    /* As another number, which finds out what it is. */
    own = pair_of(SOCK_STREAM, &other);
    child = start_with(-1, other, "looks", NULL);
    MUST(close(other) == 0 && write(own, "hello", 5) == 5);
    SAY("%s", end_of(child));
    SAY("%s", read_text(own));
    SAY("%s", read_text(own));
    MUST(close(own) == 0);
    own = pair_of(SOCK_DGRAM, &other);
    child = start_with(-1, other, "looks", NULL);
    MUST(close(other) == 0 && write(own, "hello", 5) == 5);
    SAY("%s", end_of(child));
    SAY("%s", read_text(own));
    MUST(close(own) == 0);

    /* A server, which the child serves, also after this program has closed it. */
    int server = new_server("server");

    child = start_with(-1, server, "serves", NULL);
    MUST(close(server) == 0);
    own = new_socket(SOCK_STREAM);
    CALL(connect_to(own, "server"));
    CALL(write(own, "turn", 4));
    SAY("%s", read_text(own));
    MUST(close(own) == 0);
    SAY("%s", end_of(child));
    own = new_socket(SOCK_STREAM);
    CALL(connect_to(own, "server"));
    MUST(close(own) == 0 && unlink("server") == 0);

    /* A client, whose number we hear. */
    server = new_server("server");
    child = start_with(-1, -1, "calls", "server");
    own = accept(server, NULL, NULL);
    CALL(getsockopt(own, SOL_SOCKET, SO_PEERCRED, &program, &size));
    SAY("the child's number: %d", program.pid == child);
    SAY("%s", read_text(own));
    CALL(write(own, "answer", 6));
    SAY("%s", end_of(child));
    close_all(own, server);
    MUST(unlink("server") == 0);

    /* A server that ends without closing, and its name stays. */
    child = start_with(-1, -1, "binds", "server");
    own = new_socket(SOCK_STREAM);
    for (int i = 0; i < 500 && connect_to(own, "server") < 0; i++)
        sleep_for(10);
    CALL(write(own, "x", 1));
    MUST(kill(child, SIGKILL) == 0);
    end_of(child);
    CALL_OURS("0", read(own, &program, 1)); /* as of one that closes; Linux: ECONNRESET */
    MUST(close(own) == 0);
    own = new_socket(SOCK_STREAM);
    CALL(connect_to(own, "server"));
    CALL(bind_to(own, "server"));
    CALL(unlink("server"));
    CALL(bind_to(own, "server"));
    CALL(unlink("server"));
    MUST(close(own) == 0);

    /* Named pipes: the child opens it, or gets it as 0 and then is its only reader. */
    MUST(mkfifo("pipe", 0644) == 0);
    child = start_with(-1, -1, "writes", "pipe");
    SAY("%s", text_of("pipe"));
    SAY("%s", end_of(child));

    const int keeps = open("pipe", O_RDWR), reader = open("pipe", O_RDONLY | O_CLOEXEC);
    int to_child, from_child[2];

    MUST(pipe2(from_child, O_CLOEXEC) == 0);

    char *args[] = { CHILD, "cat", NULL };
    posix_spawn_file_actions_t actions;

    MUST(posix_spawn_file_actions_init(&actions) == 0);
    MUST(posix_spawn_file_actions_adddup2(&actions, reader, 0) == 0);
    MUST(posix_spawn_file_actions_adddup2(&actions, from_child[1], 1) == 0);
    MUST(posix_spawn_file_actions_addclose(&actions, keeps) == 0);
    MUST(posix_spawn(&child, CHILD, &actions, NULL, args, environ) == 0);
    posix_spawn_file_actions_destroy(&actions);
    to_child = open("pipe", O_WRONLY | O_CLOEXEC);
    MUST(close(keeps) == 0 && close(reader) == 0 && close(from_child[1]) == 0);

    const int again = open("pipe", O_WRONLY | O_NONBLOCK); /* only the child reads now */

    SAY("the child reads: %d", again >= 0);
    MUST(close(again) == 0);
    CALL(write(to_child, "to the child", 12));
    SAY("%s", read_text(from_child[0]));
    CALL(close(to_child));
    SAY("%s, %s", end_of(child), read_text(from_child[0]));
    CALL(open("pipe", O_WRONLY | O_NONBLOCK));
    MUST(close(from_child[0]) == 0 && unlink("pipe") == 0);
}

static int look(void)
{
    struct stat info;
    char line[100], piece[6] = "";
    int type = 0;
    socklen_t size = sizeof type;
    const bool is_socket = fstat(GIVEN, &info) == 0 && S_ISSOCK(info.st_mode);

    if (recv(GIVEN, piece, 5, 0) != 5 || getsockopt(GIVEN, SOL_SOCKET, SO_TYPE, &type, &size) != 0)
        return 2;
    snprintf(line, sizeof line, "a socket: %d, type %d, \"%s\"", is_socket, type, piece);
    return write(GIVEN, line, strlen(line)) != (ssize_t)strlen(line);
}

static int call_server(const char *path)
{
    const int number = new_socket(SOCK_STREAM);

    if (connect_to(number, path) != 0 || write(number, "a question", 10) != 10)
        return 2;
    return strcmp(read_text(number), "answer") != 0;
}

static int write_in(const char *path)
{
    const int number = open(path, O_WRONLY);

    return number < 0 || write(number, "by a child", 10) != 10;
}

static int child_works(int count, char **args)
{
    const char *word = count > 1 ? args[1] : "";

    if (strcmp(word, "looks") == 0)
        return look();
    if (strcmp(word, "serves") == 0) {
        int server = GIVEN;

        echo_one(&server);
        return 0;
    }
    if (strcmp(word, "calls") == 0)
        return call_server(args[2]);
    if (strcmp(word, "writes") == 0)
        return write_in(args[2]);
    if (strcmp(word, "binds") == 0) {
        new_server(args[2]);
        sleep_for(20000);
        return 3;
    }
    return child_acts(count, args);
}

/* ---- Only ours ---- */

#ifndef ON_LINUX

/* How many names there are in this folder, without `.` and `..`. */
static int names_in(const char *folder)
{
    DIR *all = opendir(folder);
    int count = 0;

    if (!all)
        return 0;
    while (readdir(all))
        count++;
    closedir(all);
    return count - 2;
}

static int own_names(void)
{
    char folder[40];

    snprintf(folder, sizeof folder, "/proc/%d/shared", (int)getpid());
    return names_in(folder);
}

static void nothing_left(void)
{
    MUST(own_names() == 0);
    MUST(names_in("/shared/pipes") == 0);
}

/* What is left by others, which Linux can't tell. */
static void other_cases(void)
{
    struct stat info;
    char target[200], other[220];
    int child;

    /* The names of a server and of its clients, which go when they aren't needed. */
    const int server = new_server("/tmp/local-server"), client = new_socket(SOCK_STREAM);

    MUST(connect_to(client, "/tmp/local-server") == 0);
    MUST(own_names() == 6); /* two of the server, and four until it accepts */
    MUST(close(accept(server, NULL, NULL)) == 0 && own_names() == 2);
    close_all(server, client);
    nothing_left();

    /* Many that nobody accepts. */
    const int busy = new_server("/tmp/local-busy");
    int many[200], count = 0;

    for (; count < 200; count++) {
        many[count] = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0);
        if (connect_to(many[count], "/tmp/local-busy") < 0)
            break;
    }
    MUST(count > 10 && count < 200 && errno == EAGAIN);
    MUST(close(busy) == 0);
    for (int i = 0; i <= count; i++)
        MUST(close(many[i]) == 0);
    nothing_left();
    MUST(unlink("/tmp/local-busy") == 0);

    /* A program that is ended by force: the next one at that path works. */
    MUST(unlink("/tmp/local-server") == 0);
    child = start_itself("binds", "/tmp/local-server", 0, 1);
    for (int i = 0; i < 500 && stat("/tmp/local-server", &info) < 0; i++)
        sleep_for(10);
    MUST(kill(child, SIGKILL) == 0);
    end_of(child);
    MUST(stat("/tmp/local-server", &info) == 0 && S_ISSOCK(info.st_mode) && unlink("/tmp/local-server") == 0);

    /* The stream of a pipe is gone, as after a restart. */
    MUST(mkfifo("/tmp/local-pipe", 0644) == 0 && names_in("/shared/pipes") == 3);
    MUST(b2h_link_target("/tmp/local-pipe", target, sizeof target) == OK && res2h_remove(target) == OK);
    MUST(open("/tmp/local-pipe", O_RDONLY) == -1 && errno == ENOENT);
    MUST(lstat("/tmp/local-pipe", &info) == 0 && S_ISFIFO(info.st_mode));
    MUST(unlink("/tmp/local-pipe") == 0);
    nothing_left();

    /* One of our own programs reads and writes in it, by the link. */
    Stream *reader, *writer;
    size_t got;

    MUST(mkfifo("/tmp/local-pipe", 0644) == 0);
    MUST(res2h_stream_open("/tmp/local-pipe", OPEN_WRITE, &writer, 0) == OK);
    MUST(res2h_stream_open("/tmp/local-pipe", OPEN_READ, &reader, 0) == OK);
    MUST(res2h_stream_write(writer, "x", 1, NULL, 0) == OK);
    MUST(res2h_stream_read(reader, other, 1, &got, 0) == OK && got == 1);
    res2h_stream_close(reader);
    res2h_stream_close(writer);
    MUST(unlink("/tmp/local-pipe") == 0);
    nothing_left();
}

/* On a card, here one in memory: the links are there, and what they lead to isn't. */
static void on_card(void)
{
    struct stat info;
    const int server = new_server("/sd/server"), client = new_socket(SOCK_STREAM);

    MUST(connect_to(client, "/sd/server") == 0);
    close_all(server, client);
    MUST(lstat("/sd/server", &info) == 0 && S_ISSOCK(info.st_mode) && unlink("/sd/server") == 0);
    MUST(mkfifo("/sd/pipe", 0644) == 0);

    const int both = open("/sd/pipe", O_RDWR);

    MUST(both >= 0 && write(both, "x", 1) == 1 && strcmp(read_text(both), "x") == 0 && close(both) == 0);
    MUST(unlink("/sd/pipe") == 0 && lstat("/sd/pipe", &info) == -1);
    nothing_left();
}

static int64_t time_ms(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec * INT64_C(1000) + now.tv_nsec / 1000000;
}

static void *answer_turns(void *data)
{
    char byte;

    while (read(*(int *)data, &byte, 1) == 1)
        MUST(write(*(int *)data, &byte, 1) == 1);
    return NULL;
}

static void *drain(void *data)
{
    static char piece[32768];

    for (size_t total = 0; total < 2 * MUCH;) {
        const ssize_t got = read(*(int *)data, piece, sizeof piece);

        MUST(got > 0);
        total += (size_t)got;
    }
    return NULL;
}

static void measure(void)
{
    static char piece[32768];
    enum { TURNS = 500, OPENINGS = 20 };
    char line[120], byte = 'x';
    pthread_t thread;
    int other, own = pair_of(SOCK_STREAM, &other);
    int64_t start = time_ms(), much, turns, calls;

    MUST(pthread_create(&thread, NULL, drain, &other) == 0);
    for (size_t left = 2 * MUCH; left > 0; left -= sizeof piece)
        MUST(write(own, piece, sizeof piece) == sizeof piece);
    MUST(pthread_join(thread, NULL) == 0);
    much = time_ms() - start;

    MUST(pthread_create(&thread, NULL, answer_turns, &other) == 0);
    start = time_ms();
    for (int i = 0; i < TURNS; i++)
        MUST(write(own, &byte, 1) == 1 && read(own, &byte, 1) == 1);
    turns = time_ms() - start;
    MUST(shutdown(own, SHUT_WR) == 0 && pthread_join(thread, NULL) == 0);
    close_all(own, other);

    const int server = new_server("/tmp/local-server");

    start = time_ms();
    for (int i = 0; i < OPENINGS; i++) {
        own = new_socket(SOCK_STREAM);
        MUST(connect_to(own, "/tmp/local-server") == 0);
        close_all(accept(server, NULL, NULL), own);
    }
    calls = time_ms() - start;
    MUST(close(server) == 0 && unlink("/tmp/local-server") == 0);
    snprintf(line, sizeof line, "2 MB at %d KB/s; a turn of 1 byte %d us; connect, accept and close %d us",
             (int)(2048 * INT64_C(1000) / (much ? much : 1)), (int)(turns * 1000 / TURNS), (int)(calls * 1000 / OPENINGS));
    b2h_log(line);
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
    if (count > 1 && strcmp(args[1], "d") == 0) {
        on_card();
        return 0;
    }
#endif
    compare_begin();
    children_begin();
    socket_names();
    connections();
    pairs();
    much_each_way();
    messages();
    named_pipes();
    cancelled();
    with_children();
    children_end();
    SAY("the next number: %d", new_socket(SOCK_STREAM));
#ifndef ON_LINUX
    nothing_left();
#endif
    return compare_end();
}
