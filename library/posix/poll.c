/* posix.1: waiting for several numbers, on the kernel's res_wait. */
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdlib.h>
#include <sys/select.h>

#include "sockets.h"
#include "threads.h"

#include "../base2h/clock.h"

#define READ_BITS  (POLLIN | POLLRDNORM)
#define WRITE_BITS (POLLOUT | POLLWRNORM)
#define NO_LIMIT INT64_MAX

/* A signal that comes right before a wait doesn't end it, as in signal-wait.c: with a mask, which is for who can't lose
 * one, each wait is short. */
#define PIECE_MS 50

/* ---- What to wait for ---- */

/* One wait for each side of each number. */
typedef struct {
    Wait waits[WAIT_MOST];
    struct {
        struct pollfd *of;
        short bits; /* what it says when it is ready */
        bool looks; /* of UDP after connect: what came may be another's, which doesn't count */
    } sides[WAIT_MOST];
    int count;
} Sides;

/* false: too many. */
static bool add_side(Sides *sides, struct pollfd *of, Stream *stream, WaitFor wanted, int bits,
                     bool looks)
{
    if (sides->count == WAIT_MOST)
        return false;
    sides->waits[sides->count] = (Wait){ .handle = HANDLE(stream), .wanted = wanted };
    sides->sides[sides->count].of = of;
    sides->sides[sides->count].bits = (short)bits;
    sides->sides[sides->count].looks = looks;
    sides->count++;
    return true;
}

/* What the kernel doesn't know of a socket. */
typedef struct {
    short ready;    /* already */
    int never;      /* what it never is */
    bool looks;     /* as in Sides */
    Stream *writer; /* of UDP, where there was no room; of a local one, where it sends. NULL: the socket's own */
    Stream *server; /* of a local one that wasn't accepted yet: when it ends, all must be looked at again */
} SocketSide;

/* A port of its own first, or nothing would come. A message is sent at once, unless the last one had no room. */
static void look_at_udp(Socket *socket, int events, SocketSide *side)
{
    __lock(socket->lock);

    const bool fails = udp_begin(socket) < 0; /* as the call will */

    side->writer = socket->messages.full;
    side->looks = socket->state == SOCKET_CONNECTED;
    __unlock(socket->lock);
    if (fails || !side->writer)
        side->ready |= events & WRITE_BITS;
    if (fails || (events & READ_BITS && udp_has_message(socket)))
        side->ready |= events & READ_BITS;
}

static void look_at_local(Socket *socket, int events, SocketSide *side)
{
    __lock(socket->lock);
    if (socket->type == SOCK_STREAM) {
        side->server = local_look(socket);
        side->writer = socket->local->writer;
    } else {
        if (udp_begin(socket) < 0) /* as the call will */
            side->ready |= events & (READ_BITS | WRITE_BITS);
        if (socket->messages.has_message)
            side->ready |= events & READ_BITS;
        side->writer = socket->local->other;
        if (!side->writer) /* it needs an address, and only its stream knows if there is room */
            side->ready |= events & WRITE_BITS;
    }
    __unlock(socket->lock);
}

/* false: it isn't one. */
static bool look_at_socket(const struct pollfd *of, SocketSide *side)
{
    Socket *socket = socket_hold(of->fd, NULL);

    if (!socket)
        return false;
    if (socket->local)
        look_at_local(socket, of->events, side);
    else if (socket->type == SOCK_DGRAM)
        look_at_udp(socket, of->events, side);
    if (!socket_stream(socket)) /* nothing would wait */
        side->ready = of->events & (READ_BITS | WRITE_BITS);
    else if (socket->type == SOCK_STREAM && (socket->state == SOCKET_BOUND || socket->state == SOCKET_LISTENING))
        side->never = WRITE_BITS;
    if (socket->receiving_ended || socket_has_ahead(socket))
        side->ready |= of->events & READ_BITS;
    if (socket->sending_ended)
        side->ready |= of->events & WRITE_BITS;
    socket_release(socket);
    return true;
}

/* What is known without waiting goes in revents, and the rest in sides. false: too many. */
static bool add_number(Sides *sides, struct pollfd *of)
{
    SocketSide side = { 0 };

    of->revents = 0;
    if (of->fd < 0)
        return true;

    const bool is_socket = look_at_socket(of, &side); /* first: it may change the flags */
    const int known = side.ready, flags = descriptor_flags(of->fd), way = flags & O_ACCMODE;
    const int asked = of->events & ~known & ~side.never, to_read = asked & READ_BITS, to_write = asked & WRITE_BITS;

    of->revents = (short)known;
    if (is_socket && !to_read && !to_write)
        return true;

    Stream *stream = flags < 0 ? NULL : descriptor_stream(of->fd);

    if (is_socket && !stream && errno == ENOTCONN) { /* another thread has just ended it */
        of->revents = (short)(known | to_read | to_write);
        return true;
    }
    if (flags < 0 || (!stream && errno != EISDIR)) {
        of->revents = POLLNVAL;
        return true;
    }
    if (!stream || descriptor_is_file(of->fd)) { /* whatever way it was opened, as in Linux */
        of->revents = (short)(to_read | to_write);
        return true;
    }
    if (side.server && !add_side(sides, of, side.server, WAIT_READ, 0, false))
        return false;
    /* The side that it wasn't opened for would be ready at once, with an error. */
    if (to_read && way != O_WRONLY && !add_side(sides, of, stream, WAIT_READ, to_read, side.looks))
        return false;
    if (to_write && way != O_RDONLY) {
        Stream *writer = side.writer ? side.writer : descriptor_stream_to_write(of->fd);

        return !writer || add_side(sides, of, writer, WAIT_WRITE, to_write, false);
    }
    return true;
}

static int count_ready(const struct pollfd *all, nfds_t count)
{
    int ready = 0;

    for (nfds_t i = 0; i < count; i++)
        ready += all[i].revents != 0;
    return ready;
}

/* ---- Waiting ---- */

static int64_t now_us(void)
{
    int64_t now = 0;

    b2h_clock_uptime(&now);
    return now;
}

/* end_us: 0, don't wait; NO_LIMIT. */
static uint32_t ms_until(int64_t end_us)
{
    if (end_us == 0)
        return 0;
    if (end_us == NO_LIMIT)
        return FOREVER;

    const int64_t left = end_us - now_us();

    return left <= 0 ? 0 : left / 1000 >= INT_MAX ? INT_MAX : (uint32_t)((left + 999) / 1000);
}

/* The first thing of each call, so that a function that runs while it prepares isn't missed. */
static unsigned begin_wait(void)
{
    signals_begin_wait();
    return signals_run_count();
}

/* Whether a function has run since then, which ends every wait here, also one with SA_RESTART. */
static bool was_interrupted(bool has_mask, unsigned runs_before)
{
    return has_mask ? signals_run_count() != runs_before : !signals_repeat_sleep();
}

/* One wait, which pthread_cancel can end too: ERROR_CANCELLED. ERROR_INTERRUPTED also for no reason. */
static Error wait_once(Sides *sides, uint32_t limit_ms)
{
    PosixThread *own = own_thread();

    if (cancel_is_due(own))
        return ERROR_CANCELLED;
    if (!can_cancel_wait(own))
        return res2h_wait(sides->waits, sides->count, limit_ms);
    if (sides->count == WAIT_MOST) { /* there is no room for the thread's own stream */
        const Error e = res2h_wait(sides->waits, sides->count, limit_ms < PIECE_MS ? limit_ms : PIECE_MS);

        return e == ERROR_TIME_LIMIT && limit_ms > PIECE_MS ? ERROR_INTERRUPTED : e;
    }

    Wait *wake = &sides->waits[sides->count];

    *wake = (Wait){ .handle = HANDLE(own->wake), .wanted = WAIT_READ };

    const Error e = res2h_wait(sides->waits, sides->count + 1, limit_ms);

    if (e != OK || !wake->ready)
        return e;
    forget_wakes(own);
    for (int i = 0; i < sides->count; i++)
        if (sides->waits[i].ready)
            return OK;
    return ERROR_INTERRUPTED;
}

/* ERROR_TIME_LIMIT: nothing was ready in time. ERROR_INTERRUPTED: by a function. ERROR_GONE: another thread has closed
 * one of them. ERROR_CANCELLED. */
static Error wait_for_sides(Sides *sides, int64_t end_us, bool has_mask, unsigned runs_before)
{
    for (;;) {
        const uint32_t left = ms_until(end_us), piece = has_mask && left > PIECE_MS ? PIECE_MS : left;
        /* A function that has run since the call began wouldn't end the kernel's wait. */
        const uint32_t limit = was_interrupted(has_mask, runs_before) ? 0 : piece;
        const Error e = wait_once(sides, limit);

        if (e != ERROR_TIME_LIMIT && e != ERROR_INTERRUPTED)
            return e;
        if (was_interrupted(has_mask, runs_before))
            return ERROR_INTERRUPTED;
        if (e == ERROR_TIME_LIMIT && limit == left && left < INT_MAX) /* that is only the longest wait at once */
            return e;
    }
}

/* After a wait, what is ready. Of a side that must be looked at, maybe nothing. */
static void tell_ready(const Sides *sides)
{
    for (int i = 0; i < sides->count; i++) {
        SocketSide side = { 0 };

        if (!sides->waits[i].ready)
            continue;
        if (sides->sides[i].looks &&
            look_at_socket(&(struct pollfd){ .fd = sides->sides[i].of->fd, .events = READ_BITS }, &side) && !side.ready)
            continue;
        sides->sides[i].of->revents |= sides->sides[i].bits;
    }
}

static int poll_until(struct pollfd *all, nfds_t count, int64_t end_us, bool has_mask, unsigned runs_before)
{
    Sides sides;
    Error e = OK;

    if (count > DESCRIPTORS_MOST)
        return failed(EINVAL);
    do {
        sides.count = 0;
        for (nfds_t i = 0; i < count; i++)
            if (!add_number(&sides, &all[i]))
                return failed(EINVAL);
        if (count_ready(all, count) > 0) {
            if (sides.count == 0)
                break;
            end_us = 0;
        }
        e = wait_for_sides(&sides, end_us, has_mask, runs_before);
        if (e == OK)
            tell_ready(&sides);
        /* ERROR_GONE: its number is free now. OK: what came didn't count. Look again. */
    } while (e == ERROR_GONE || (e == OK && count_ready(all, count) == 0));

    const int ready = count_ready(all, count);

    return ready > 0 || e == ERROR_TIME_LIMIT ? ready : result_of(e);
}

/* mask NULL: as it is. When the thread was cancelled: ECANCELED, and the caller ends it. */
static int poll_with_mask(struct pollfd *all, nfds_t count, int64_t end_us, const sigset_t *mask, unsigned runs_before)
{
    SignalBits old;

    if (!mask)
        return poll_until(all, count, end_us, false, runs_before);
    if (signals_block(signal_bits(mask), &old) < 0)
        return -1;

    const int result = poll_until(all, count, end_us, true, runs_before), error = errno;

    signals_block(old, &(SignalBits){ 0 });
    errno = error;
    return result;
}

/* ---- What programs call: poll ---- */

/* When this time from now is over. */
static int64_t end_after(int64_t seconds, int64_t us)
{
    if (seconds == 0 && us == 0)
        return 0;
    return seconds >= NO_LIMIT / 2000000 ? NO_LIMIT : now_us() + seconds * 1000000 + us;
}

/* false: it isn't a time. */
static bool end_of_time(const struct timespec *limit, int64_t *end_us)
{
    if (limit && (limit->tv_sec < 0 || limit->tv_nsec < 0 || limit->tv_nsec >= 1000000000))
        return false;
    *end_us = limit ? end_after(limit->tv_sec, (limit->tv_nsec + 999) / 1000) : NO_LIMIT;
    return true;
}

static int end_if_cancelled(int result)
{
    if (result < 0)
        pthread_testcancel();
    return result;
}

PUBLIC int poll(struct pollfd *all, nfds_t count, int limit_ms)
{
    pthread_testcancel();

    const unsigned runs_before = begin_wait();

    return end_if_cancelled(poll_with_mask(all, count,
                                           limit_ms < 0 ? NO_LIMIT : end_after(0, limit_ms * INT64_C(1000)), NULL,
                                           runs_before));
}

PUBLIC int ppoll(struct pollfd *all, nfds_t count, const struct timespec *limit, const sigset_t *mask)
{
    pthread_testcancel();

    const unsigned runs_before = begin_wait();
    int64_t end_us;

    if (!end_of_time(limit, &end_us))
        return failed(EINVAL);
    return end_if_cancelled(poll_with_mask(all, count, end_us, mask, runs_before));
}

/* ---- select ---- */

typedef struct {
    fd_set *read, *write, *other; /* each can be NULL. Nothing is ever ready in `other` */
} Sets;

static bool has(const fd_set *set, int number)
{
    return set && FD_ISSET(number, set);
}

static bool is_wanted(const Sets *sets, int number)
{
    return has(sets->read, number) || has(sets->write, number) || has(sets->other, number);
}

/* Each number once. Returns how many. */
static nfds_t sets_to_poll(const Sets *sets, int end, struct pollfd *all)
{
    nfds_t count = 0;

    for (int number = 0; number < end; number++)
        if (is_wanted(sets, number))
            all[count++] = (struct pollfd){ .fd = number, .events = (short)((has(sets->read, number) ? POLLIN : 0) |
                                                                           (has(sets->write, number) ? POLLOUT : 0)) };
    return count;
}

/* Leaves in the set only those that are ready. Returns how many. */
static int keep_ready(fd_set *set, int end, const struct pollfd *all, nfds_t count, int bit)
{
    int ready = 0;

    if (!set)
        return 0;
    for (int i = 0; i * NFDBITS < end; i++) /* whole words, as in Linux */
        set->fds_bits[i] = 0;
    for (nfds_t i = 0; i < count; i++)
        if (all[i].revents & bit) {
            FD_SET(all[i].fd, set);
            ready++;
        }
    return ready;
}

static bool any_not_open(const struct pollfd *all, nfds_t count)
{
    for (nfds_t i = 0; i < count; i++)
        if (all[i].revents & POLLNVAL)
            return true;
    return false;
}

static int select_until(int end, const Sets *sets, int64_t end_us, const sigset_t *mask,
                        unsigned runs_before)
{
    nfds_t count = 0;

    if (end < 0)
        return failed(EINVAL);
    if (end > FD_SETSIZE)
        end = FD_SETSIZE;
    for (int number = 0; number < end; number++)
        count += is_wanted(sets, number);

    struct pollfd *all = count ? malloc(count * sizeof *all) : NULL;

    if (count && !all)
        return -1;
    sets_to_poll(sets, end, all);

    int result = poll_with_mask(all, count, end_us, mask, runs_before), error = errno;

    if (result > 0 && any_not_open(all, count)) {
        result = -1;
        error = EBADF;
    }
    if (result >= 0) /* after an error they stay as they were */
        result = keep_ready(sets->read, end, all, count, POLLIN) + keep_ready(sets->write, end, all, count, POLLOUT) +
                 keep_ready(sets->other, end, all, count, 0);
    free(all);
    errno = error;
    return end_if_cancelled(result);
}

PUBLIC int select(int end, fd_set *restrict read, fd_set *restrict write, fd_set *restrict other,
                  struct timeval *restrict limit)
{
    pthread_testcancel();

    const unsigned runs_before = begin_wait();

    if (limit && (limit->tv_sec < 0 || limit->tv_usec < 0))
        return failed(EINVAL);
    return select_until(end, &(Sets){ read, write, other }, limit ? end_after(limit->tv_sec, limit->tv_usec) : NO_LIMIT,
                        NULL, runs_before);
}

PUBLIC int pselect(int end, fd_set *restrict read, fd_set *restrict write, fd_set *restrict other,
                   const struct timespec *restrict limit, const sigset_t *restrict mask)
{
    pthread_testcancel();

    const unsigned runs_before = begin_wait();
    int64_t end_us;

    if (!end_of_time(limit, &end_us))
        return failed(EINVAL);
    return select_until(end, &(Sets){ read, write, other }, end_us, mask, runs_before);
}
