/* The emulator's network, the other half: the list of connections, and the thread that waits
 * for all their sockets in one epoll and turns what Linux says into the events of network.h. */
#include <errno.h>
#include <netinet/ip_icmp.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>

#include "kernel.h"
#include "log.h"
#include "network_internal.h"
#include "pc.h"
#include "platform.h"

#define STACK 8192
#define WAKE_NUMBER 0 /* of the eventfd in the epoll; connections start at 1 */

Lock network_lock;
NetworkConnection *network_connections;
unsigned network_count;
Device *network_device;
static uint64_t last_number;
static int epoll_fd = -1, wake_fd = -1;
static Thread *thread;  /* NULL when it isn't running */
static Thread *stopper; /* waits for the thread to end, or NULL */

/* ---- The list. With the lock held ---- */

/* Takes over fd, also on an error, which closes it. */
Error network_add(Kind kind, int fd, void *owner, NetworkConnection **out)
{
    NetworkConnection *c = network_count < NETWORK_CONNECTIONS ? mem_alloc(sizeof *c) : NULL;

    if (!c) {
        close(fd);
        return ERROR_NO_MEMORY;
    }
    *c = (NetworkConnection){ .next = network_connections, .number = ++last_number, .kind = kind,
                              .fd = fd, .owner = owner };
    network_connections = c;
    network_count++;
    *out = c;
    return OK;
}

/* Only after connect, listen or bind: before, Linux would report a false hang-up. */
void network_watch(const NetworkConnection *c)
{
    struct epoll_event event = { .events = EPOLLIN | EPOLLOUT | EPOLLRDHUP | EPOLLET,
                                 .data.u64 = c->number };

    if (epoll_ctl(epoll_fd, EPOLL_CTL_ADD, c->fd, &event) != 0)
        kernel_crash("network: cannot watch a socket: %s", strerror(errno));
}

void network_drop(NetworkConnection *c)
{
    NetworkConnection **at = &network_connections;

    if (c->kind == KIND_TCP && c->fd >= 0) {
        /* With unread data, Linux's close() drops what is still to be sent. So end our side
         * first and read away what is there. Data that arrives later still resets the
         * connection, and nothing can be done about that. The loop is bounded for a sender
         * that never stops. */
        shutdown(c->fd, SHUT_WR);
        for (int i = 0; i < 16; i++)
            if (recv(c->fd, NULL, 1 << 30, MSG_TRUNC | MSG_DONTWAIT) <= 0)
                break;
    }
    if (c->fd >= 0)
        close(c->fd); /* also takes it out of the epoll */
    while (*at != c)
        at = &(*at)->next;
    *at = c->next;
    network_count--;
    mem_free(c);
}

static NetworkConnection *find(uint64_t number)
{
    NetworkConnection *c = network_connections;

    while (c && c->number != number)
        c = c->next;
    return c;
}

/* The error that Linux keeps for the socket, which reading clears. */
static int take_error(int fd)
{
    int reason = 0;
    socklen_t size = sizeof reason;

    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &reason, &size) != 0)
        return errno;
    return reason;
}

/* ---- The thread: from Linux's events to ours. With the lock held ---- */

static void tell_failed(NetworkConnection *c, Error error)
{
    c->failed = true;
    if (c->failed_told)
        return;
    c->failed_told = true;
    network_failed_event(network_device, c->owner, error);
}

static void tcp_event(NetworkConnection *c, uint32_t events)
{
    /* A send or receive may have taken the error before us, and noted it in failed. */
    int reason = events & EPOLLERR ? take_error(c->fd) : 0;

    if (c->connecting) {
        if (reason) {
            Error error = network_error(reason, "connect", 0);

            /* Such as a reset in the middle of the handshake. */
            tell_failed(c, error == ERROR_BAD_REQUEST ? ERROR_NETWORK_CONNECTION_LOST : error);
            return;
        }
        if (!(events & EPOLLOUT))
            return;
        c->connecting = false;
        if (c->ended)
            shutdown(c->fd, SHUT_WR);
        network_connected_event(network_device, c->owner);
    }
    if (reason || c->failed) {
        tell_failed(c, ERROR_NETWORK_CONNECTION_LOST);
        return;
    }
    if (events & (EPOLLIN | EPOLLRDHUP | EPOLLHUP))
        network_data_event(network_device, c->owner);
    if (events & EPOLLOUT && c->wants_room) {
        c->wants_room = false;
        network_room_event(network_device, c->owner);
    }
}

/* An answer, or the reason why nobody could be reached. Either way the ping is over. */
static void ping_event(NetworkConnection *c, uint32_t events)
{
    void *owner = c->owner;
    uint32_t us = (uint32_t)(time_now_us() - c->sent_us);
    Error error = OK;

    if (events & EPOLLERR && take_error(c->fd)) {
        error = ERROR_NETWORK_UNREACHABLE;
        us = 0;
    } else {
        struct icmphdr answer;

        /* The rest of the datagram is dropped. */
        if (recv(c->fd, &answer, sizeof answer, 0) != sizeof answer ||
            answer.type != ICMP_ECHOREPLY)
            return;
    }
    network_drop(c);
    network_ping_event(network_device, owner, error, us);
}

static void socket_event(NetworkConnection *c, uint32_t events)
{
    if (c->cut)
        return; /* apply_changes tells */
    switch (c->kind) {
    case KIND_TCP:
        tcp_event(c, events);
        break;
    case KIND_SERVER:
        if (events & EPOLLIN)
            network_visitor_event(network_device, c->owner);
        break;
    case KIND_UDP:
        if (events & EPOLLERR)
            take_error(c->fd); /* a message that didn't arrive: UDP doesn't tell */
        /* Thrown away here too, or they would still be there when the connection is back. */
        if (events & EPOLLIN && (network_online() || network_discard_outside(c)))
            network_data_event(network_device, c->owner);
        if (events & EPOLLOUT && c->wants_room) {
            c->wants_room = false;
            network_room_event(network_device, c->owner);
        }
        break;
    case KIND_PING:
        ping_event(c, events);
        break;
    }
}

/* What network-interfaces.c noted: closes what was cut, and sends the events. */
static void apply_changes(void)
{
    NetworkConnection *next;

    for (NetworkConnection *c = network_connections; c; c = next) {
        next = c->next;
        if (!c->cut || c->fd < 0)
            continue;
        if (c->kind == KIND_PING) {
            void *owner = c->owner;

            network_drop(c);
            network_ping_event(network_device, owner, ERROR_NETWORK_UNREACHABLE, 0);
        } else {
            /* A reset: what is still to be sent doesn't get through a pulled cable. */
            const struct linger reset = { .l_onoff = 1, .l_linger = 0 };

            setsockopt(c->fd, SOL_SOCKET, SO_LINGER, &reset, sizeof reset);
            close(c->fd);
            c->fd = -1;
            tell_failed(c, c->connecting ? ERROR_NETWORK_UNREACHABLE
                                         : ERROR_NETWORK_CONNECTION_LOST);
        }
    }
    for (unsigned n = network_take_changes(); n > 0; n--)
        network_interfaces_changed_event(network_device);
}

static void run_network(void *arg)
{
    struct epoll_event events[16];

    (void)arg;
    lock(&network_lock);
    while (!stopper) {
        apply_changes();
        unlock(&network_lock);
        int count = epoll_wait(epoll_fd, events, sizeof events / sizeof events[0], -1);
        if (count < 0 && errno != EINTR)
            kernel_crash("network: cannot wait for the sockets: %s", strerror(errno));
        lock(&network_lock);
        for (int i = 0; i < count && !stopper; i++) {
            if (events[i].data.u64 == WAKE_NUMBER) {
                uint64_t wakes;

                if (read(wake_fd, &wakes, sizeof wakes) < 0 && errno != EAGAIN)
                    kernel_crash("network: cannot read its wake: %s", strerror(errno));
                continue;
            }
            NetworkConnection *c = find(events[i].data.u64); /* NULL: closed meanwhile */

            if (c)
                socket_event(c, events[i].events);
        }
    }
    thread = NULL;
    thread_wake(stopper);
    unlock(&network_lock);
}

/* ---- Start and stop ---- */

void network_wake(void)
{
    const uint64_t one = 1;

    if (thread && write(wake_fd, &one, sizeof one) != sizeof one)
        kernel_crash("network: cannot wake its thread: %s", strerror(errno));
}

/* After the thread, or without one. */
static void release(void)
{
    lock(&network_lock);
    network_names_cancel_all();
    while (network_connections)
        network_drop(network_connections);
    if (wake_fd >= 0)
        close(wake_fd);
    if (epoll_fd >= 0)
        close(epoll_fd);
    wake_fd = epoll_fd = -1;
    network_device = NULL; /* the kernel removes it */
    unlock(&network_lock);
}

void network_stop(void)
{
    lock(&network_lock);
    stopper = thread_self();
    network_wake();
    while (thread) {
        unlock(&network_lock);
        thread_sleep(FOREVER);
        lock(&network_lock);
    }
    stopper = NULL;
    unlock(&network_lock);
    release();
}

Error network_start(void)
{
    struct epoll_event wake = { .events = EPOLLIN, .data.u64 = WAKE_NUMBER };

    epoll_fd = epoll_create1(EPOLL_CLOEXEC);
    wake_fd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (epoll_fd < 0 || wake_fd < 0 ||
        epoll_ctl(epoll_fd, EPOLL_CTL_ADD, wake_fd, &wake) != 0) {
        log_error("network", "cannot wait for sockets: %s", strerror(errno));
        release();
        return ERROR_NO_MEMORY;
    }

    /* Before the device is there, since the module may give new ones at once. */
    lock(&network_lock);
    network_forget_settings();
    unlock(&network_lock);

    /* The thread comes after: no event before device_add has returned. */
    Device *d = device_add(&network_driver.common, "PC network", NULL);
    if (!d) {
        release();
        return ERROR_NO_MEMORY;
    }

    lock(&network_lock);
    network_device = d;
    thread = thread_create("network", run_network, NULL, STACK, PRIORITY_HIGH);
    bool created = thread != NULL;
    unlock(&network_lock);
    if (created)
        return OK;
    device_remove(d);
    release();
    return ERROR_NO_MEMORY;
}
