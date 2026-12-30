/* The PC link's socket, the emulator's cable: the file "link" in its folder. It carries a copy of
 * what the console shows, and what its user types.
 *
 * It must work after a crash too, so nothing here takes a lock or allocates memory. */
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include "pc.h"
#include "platform.h"

#define NAME "link"
#define BUFFER_SIZE (1024 * 1024)
#define PATIENCE_US 1000000 /* for a user who doesn't read */
#define PLACES 2

static int listener = -1;

/* The users are numbered from 1. User n is in places[n % PLACES], file descriptors that stay ours
 * for ever, with nowhere in them while nobody is there. So a thread that is late, and still uses
 * one who has left, reaches neither another file nor the next user. */
static int places[PLACES];
static int nowhere; /* a socket that isn't connected: all fails on it */
static atomic_uint user; /* who is there, 0 for nobody */
static unsigned last_user;
static atomic_flag changing = ATOMIC_FLAG_INIT; /* covers the changes of all these */

static _Noreturn void fail(void)
{
    fprintf(stderr, "cannot open %s/" NAME ": %s\n", folder_path(), strerror(errno));
    exit(1);
}

void link_open(void)
{
    struct sockaddr_un address = { .sun_family = AF_UNIX };
    int folder = open(folder_path(), O_PATH | O_DIRECTORY | O_CLOEXEC);

    if (folder < 0)
        fail();
    /* One left by an earlier run: the folder's lock says that nobody uses it. */
    if (unlinkat(folder, NAME, 0) < 0 && errno != ENOENT)
        fail();
    /* The folder's own path may be too long for an address. */
    snprintf(address.sun_path, sizeof address.sun_path, "/proc/self/fd/%d/" NAME, folder);
    listener = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    /* Whoever connects can do anything to this computer. */
    if (listener < 0 || fchmod(listener, 0600) < 0 ||
        bind(listener, (struct sockaddr *)&address, sizeof address) < 0 || listen(listener, 8) < 0)
        fail();
    close(folder);

    nowhere = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (nowhere < 0)
        fail();
    for (int i = 0; i < PLACES; i++)
        if ((places[i] = fcntl(nowhere, F_DUPFD_CLOEXEC, 0)) < 0)
            fail();
}

/* False if another thread is changing it. After a crash that one is stopped for ever, so then
 * this one goes on. */
static bool start_change(void)
{
    return !atomic_flag_test_and_set(&changing) || threads_frozen();
}

static void end_change(void)
{
    atomic_flag_clear(&changing);
}

/* Who is there, after letting in the next one if nobody is. */
static unsigned find_user(void)
{
    static const int buffer_size = BUFFER_SIZE;
    unsigned present = atomic_load(&user);

    if (present != 0 || listener < 0 || !start_change())
        return present;
    present = atomic_load(&user); /* another thread may have been faster */
    if (present == 0) {
        int fd = accept4(listener, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);

        if (fd >= 0) {
            /* Linux may give less, and that is enough. */
            setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &buffer_size, sizeof buffer_size);
            present = ++last_user != 0 ? last_user : ++last_user;
            dup3(fd, places[present % PLACES], O_CLOEXEC);
            close(fd);
            atomic_store(&user, present);
        }
    }
    end_change();
    return present;
}

/* Closes the connection. False if it couldn't now: whoever finds the same later does it. */
static bool drop(unsigned who)
{
    if (!start_change())
        return false;
    if (atomic_load(&user) == who) { /* no other thread has done it */
        dup3(nowhere, places[who % PLACES], O_CLOEXEC);
        atomic_store(&user, 0);
    }
    end_change();
    return true;
}

/* True if the user has left, and what they sent isn't all read. Then they stay, or a goodbye
 * would be lost: link_read drops them at its end. */
static bool left_unread(unsigned who)
{
    struct pollfd end = { .fd = places[who % PLACES], .events = POLLIN };
    char byte;

    return poll(&end, 1, 0) > 0 && (end.revents & POLLHUP) != 0 &&
           recv(end.fd, &byte, 1, MSG_PEEK | MSG_DONTWAIT) > 0;
}

/* False if the user has left, or doesn't read. */
static bool send_whole(unsigned who, const char *bytes, size_t size, uint64_t limit_us)
{
    int fd = places[who % PLACES];

    while (size > 0) {
        ssize_t n = send(fd, bytes, size, MSG_NOSIGNAL | MSG_DONTWAIT);

        if (n >= 0) {
            bytes += n;
            size -= (size_t)n;
        } else if (errno == EAGAIN) {
            struct pollfd room = { .fd = fd, .events = POLLOUT };
            uint64_t now = time_now_us();

            if (now >= limit_us)
                return false;
            poll(&room, 1, (int)((limit_us - now) / 1000) + 1);
        } else if (errno != EINTR) {
            return false;
        }
    }
    return true;
}

void link_write(const void *bytes, size_t size)
{
    unsigned who = find_user();

    /* Not to the next one: it is meant for the one who has left. */
    if (who != 0 && !send_whole(who, bytes, size, time_now_us() + PATIENCE_US) && !left_unread(who))
        drop(who);
}

void link_copy(const char *text, size_t size)
{
    uint64_t limit_us = time_now_us() + PATIENCE_US; /* for all of them together */
    unsigned who;

    while ((who = find_user()) != 0 && !send_whole(who, text, size, limit_us))
        if (left_unread(who) || !drop(who))
            return;
}

size_t link_read(void *buf, size_t size)
{
    unsigned who = find_user();

    if (who == 0 || size == 0)
        return 0;
    ssize_t n = recv(places[who % PLACES], buf, size, MSG_DONTWAIT);
    if (n > 0)
        return (size_t)n;
    if (n == 0 || (errno != EAGAIN && errno != EINTR))
        drop(who);
    return 0;
}

bool link_has_user(void)
{
    return find_user() != 0;
}
