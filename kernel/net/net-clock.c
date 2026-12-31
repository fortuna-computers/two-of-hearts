#include "net/net-clock.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "clock.h"
#include "database.h"
#include "log.h"
#include "net/interfaces.h"
#include "net/internal.h"
#include "net/net-settings.h"
#include "platform_limits.h"
#include "stream.h"

#define MINUTE_MS (60 * 1000)
#define LIMIT_MS 5000   /* to find the server, and again for its answer */
#define ANSWER_SIZE 256 /* some servers add something after the packet */

/* net_lock covers all below. */
char net_clock_set[DATE_SIZE] = "never";
char net_clock_error[80];
static bool is_off; /* for tests */
static bool to_ask; /* at once, and not when the wait is over */
static uint32_t first_wait_ms = MINUTE_MS, most_wait_ms = 60 * MINUTE_MS, again_ms = 24 * 60 * MINUTE_MS;

static Thread *thread; /* only of the thread `net`. NULL until there is something to ask */

/* ---- The packets ---- */

enum { STRATUM = 1, ORIGIN = 24, RECEIVED = 32, SENT = 40 }; /* where they are */
#define VERSION_4 (4 << 3)
#define MODE_CLIENT 3
#define MODE_SERVER 4
#define LEAP_UNKNOWN 3
#define SECONDS_1900_TO_1970 INT64_C(2208988800)

void ntp_make_question(uint8_t packet[NTP_SIZE], const uint8_t random[NTP_RANDOM_SIZE])
{
    memset(packet, 0, NTP_SIZE);
    packet[0] = VERSION_4 | MODE_CLIENT;
    memcpy(packet + SENT, random, NTP_RANDOM_SIZE); /* not our time, which is nobody's business */
}

static uint32_t read_32(const uint8_t *from)
{
    return (uint32_t)from[0] << 24 | (uint32_t)from[1] << 16 | (uint32_t)from[2] << 8 | from[3];
}

/* In microseconds since 1970. The seconds began again from 0 in 2036. */
static int64_t read_time(const uint8_t *from)
{
    int64_t seconds = read_32(from);
    uint64_t fraction = read_32(from + 4);

    if (seconds < INT64_C(1) << 31)
        seconds += INT64_C(1) << 32;
    return (seconds - SECONDS_1900_TO_1970) * 1000000 + (int64_t)(fraction * 1000000 >> 32);
}

const char *ntp_read_answer(const uint8_t *packet, size_t size, const uint8_t random[NTP_RANDOM_SIZE],
                            uint64_t waited_us, int64_t *time)
{
    if (size < NTP_SIZE)
        return "the answer is too short";
    if ((packet[0] & 7) != MODE_SERVER)
        return "the answer isn't of a server";
    if (memcmp(packet + ORIGIN, random, NTP_RANDOM_SIZE) != 0)
        return "the answer is to another question";
    if (packet[STRATUM] == 0)
        return "the server refuses to answer";
    if (packet[STRATUM] > 15 || packet[0] >> 6 == LEAP_UNKNOWN)
        return "the server doesn't know the time";

    int64_t sent = read_time(packet + SENT);
    if (sent <= CLOCK_UNKNOWN)
        return "the server's time is before 2026";
    int64_t way = (int64_t)waited_us - (sent - read_time(packet + RECEIVED)); /* there and back */
    if (way < 0 || way > (int64_t)waited_us) /* its two times can't be right: the whole wait was the way */
        way = (int64_t)waited_us;
    *time = sent + way / 2;
    return NULL;
}

/* ---- Asking ---- */

/* May somebody be asked now? With net_lock. */
static bool is_wanted(void)
{
    if (is_off || !net_can_save || !net_settings.set_clock)
        return false;
    for (const Interface *i = interfaces; i; i = i->next)
        if (i->connected && i->texts.address[0])
            return true;
    return false;
}

/* The setting may be without a port. */
static void make_path(const char *server, char *path, size_t size)
{
    Destination to;

    if (destination_from_text(server, &to))
        snprintf(path, size, "/net/udp/%s", server);
    else if (host_from_text(server, &to) && !to.host[0] && to.address.v6)
        snprintf(path, size, "/net/udp/[%s]:123", server);
    else
        snprintf(path, size, "/net/udp/%s:123", server);
}

/* NULL: at *at_us of time_now_us it was *time. Or why not. */
static const char *ask(Stream *server, int64_t *time, uint64_t *at_us)
{
    uint8_t random[NTP_RANDOM_SIZE], packet[ANSWER_SIZE];
    size_t got;

    random_bytes(random, sizeof random);
    ntp_make_question(packet, random);
    uint64_t start_us = time_now_us();
    Error e = stream_write(server, packet, NTP_SIZE, NULL, LIMIT_MS);
    if (e == OK)
        e = stream_read(server, packet, sizeof packet, &got, LIMIT_MS);
    if (e != OK)
        return error_text(e);
    *at_us = time_now_us();
    return ntp_read_answer(packet, got, random, *at_us - start_us, time);
}

static const char *ask_server(const char *name, int64_t *time, uint64_t *at_us)
{
    char path[sizeof "/net/udp/[]:123" + sizeof net_settings.clock_server];
    Stream *server;

    make_path(name, path, sizeof path);
    Error e = stream_open(path, OPEN_WRITE, &server, LIMIT_MS);
    if (e != OK)
        return error_text(e);
    const char *problem = ask(server, time, at_us);
    stream_close(server);
    return problem;
}

/* *forward_us: how much later the clock is now. */
static Error set_clock(int64_t time, uint64_t at_us, int64_t *forward_us)
{
    Database *clock;
    int64_t before;
    Error e = db_open("/dev/clock", OPEN_WRITE, &clock, NULL, 0);

    if (e != OK)
        return e;
    e = db_get_int(clock, "time_us", &before);
    if (e == OK) {
        time += (int64_t)(time_now_us() - at_us);
        *forward_us = time - before;
        e = db_set_int(clock, "time_us", time);
    }
    if (e != OK) {
        db_abandon(clock);
        return e;
    }
    return db_close(clock);
}

/* ---- The thread ---- */

/* Nothing changed since the question, so its answer counts. */
static bool still_counts(void)
{
    lock(&net_lock);
    bool counts = is_wanted() && !to_ask;
    unlock(&net_lock);
    return counts;
}

static void note_success(const char *server, int64_t time, int64_t forward_us)
{
    uint64_t moved = (uint64_t)(forward_us < 0 ? -forward_us : forward_us);
    char text[DATE_SIZE];

    folder_date_to_text(time, text);
    lock(&net_lock);
    memcpy(net_clock_set, text, sizeof net_clock_set);
    net_clock_error[0] = '\0';
    unlock(&net_lock);
    log_info("clock", "set by %s, %" PRIu64 ".%03u s %s", server, moved / 1000000,
             (unsigned)(moved / 1000 % 1000), forward_us < 0 ? "back" : "forward");
}

/* Only the first one since it worked is in the log. */
static void note_failure(const char *server, const char *problem)
{
    lock(&net_lock);
    bool first = !net_clock_error[0];
    snprintf(net_clock_error, sizeof net_clock_error, "%s", problem);
    unlock(&net_lock);
    if (first)
        log_error("clock", "not set by %s: %s", server, problem);
}

static bool set_from(const char *server)
{
    int64_t time, forward_us;
    uint64_t at_us;
    const char *problem = ask_server(server, &time, &at_us);

    if (!still_counts())
        return false; /* it is asked again at once, or nobody wants to know */
    if (!problem) {
        Error e = set_clock(time, at_us, &forward_us);
        if (e != OK)
            problem = error_text(e);
    }
    if (problem)
        note_failure(server, problem);
    else
        note_success(server, time, forward_us);
    return !problem;
}

static void run_clock(void *arg)
{
    char server[sizeof net_settings.clock_server];
    uint64_t next_us = 0; /* when to ask */
    uint32_t wait_ms = 0; /* after the next failure */

    (void)arg;
    for (;;) {
        lock(&net_lock);
        bool wanted = is_wanted();
        if (wanted && to_ask) {
            to_ask = false;
            next_us = 0;
            wait_ms = first_wait_ms;
        }
        strcpy(server, net_settings.clock_server);
        uint32_t first_ms = first_wait_ms, most_ms = most_wait_ms, success_ms = again_ms;
        unlock(&net_lock);

        uint64_t now_us = time_now_us();
        if (!wanted) {
            thread_sleep(FOREVER); /* what makes it wanted also sets to_ask */
        } else if (now_us < next_us) {
            thread_sleep((uint32_t)((next_us - now_us + 999) / 1000));
        } else if (set_from(server)) {
            wait_ms = first_ms;
            next_us = time_now_us() + (uint64_t)success_ms * 1000;
        } else {
            next_us = time_now_us() + (uint64_t)wait_ms * 1000;
            wait_ms = wait_ms < most_ms / 2 ? wait_ms * 2 : most_ms;
        }
    }
}

void net_clock_look(void)
{
    lock(&net_lock);
    bool ask_now = to_ask && is_wanted();
    unlock(&net_lock);
    if (!ask_now)
        return;
    if (thread) {
        thread_wake(thread);
        return;
    }
    thread = thread_create("net-clock", run_clock, NULL, NET_CLOCK_STACK_SIZE, PRIORITY_NORMAL);
    if (!thread)
        note_failure("the internet", error_text(ERROR_NO_MEMORY)); /* the next event tries again */
}

/* ---- For the others ---- */

void net_clock_ask_soon(void)
{
    to_ask = true;
    net_wake();
}

void net_clock_turn_off(void)
{
    is_off = true; /* no thread looks at it yet, and net_lock isn't ready */
}

void net_clock_turn_on(void)
{
    lock(&net_lock);
    is_off = false;
    net_clock_ask_soon();
    unlock(&net_lock);
}

void net_clock_set_waits(uint32_t first_ms, uint32_t most_ms, uint32_t success_ms)
{
    lock(&net_lock);
    first_wait_ms = first_ms;
    most_wait_ms = most_ms;
    again_ms = success_ms;
    unlock(&net_lock);
}

void net_clock_init(void)
{
    if (platform_start_is_empty())
        net_clock_turn_off(); /* what starts so is a test */
}
