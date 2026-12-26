/* The emulator's clock: the PC's plus a difference, which the file "rtc" in the emulator's
 * folder keeps, as a battery would. */
#include "devices/rtc.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "log.h"
#include "pc.h"
#include "platform.h"

/* What a clock that lost its time shows: 2000-01-01 00:00 UTC. */
#define LOST_TIME_US (946684800 * INT64_C(1000000))

typedef struct {
    int64_t difference_us; /* from the PC's clock */
    bool trusted;
} Clock;

static Lock clock_lock; /* covers the clock and its file */
static Clock clock_now;

static int64_t pc_time_us(void)
{
    struct timespec t;

    clock_gettime(CLOCK_REALTIME, &t);
    return t.tv_sec * INT64_C(1000000) + t.tv_nsec / 1000;
}

static Clock lost_clock(void)
{
    return (Clock){ .difference_us = LOST_TIME_US - pc_time_us(), .trusted = false };
}

/* ---- The file: the difference, a space, "trusted" or "lost" ---- */

static void file_path(char *path, size_t size)
{
    snprintf(path, size, "%s/rtc", folder_path());
}

static bool parse(const char *text, Clock *out)
{
    char *end;

    errno = 0;
    out->difference_us = strtoll(text, &end, 10);
    if (end == text || errno != 0)
        return false;
    out->trusted = strcmp(end, " trusted\n") == 0;
    return out->trusted || strcmp(end, " lost\n") == 0;
}

/* Without a file, the PC's time. NULL, or why the file can't be used. */
static const char *load(Clock *out)
{
    char path[PATH_MAX], text[64];

    file_path(path, sizeof path);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        *out = (Clock){ .trusted = true };
        return errno == ENOENT ? NULL : strerror(errno);
    }
    ssize_t size = read(fd, text, sizeof text - 1);
    const char *error = size < 0 ? strerror(errno) : NULL;
    close(fd);
    if (error)
        return error;
    text[size] = '\0';
    return parse(text, out) ? NULL : "it isn't a difference and \"trusted\" or \"lost\"";
}

/* With the lock held. */
static bool save(const Clock *c)
{
    char path[PATH_MAX], text[64];

    file_path(path, sizeof path);
    int size = snprintf(text, sizeof text, "%lld %s\n", (long long)c->difference_us,
                        c->trusted ? "trusted" : "lost");
    if (file_save(path, text, (size_t)size))
        return true;
    log_error("rtc", "cannot save %s: %s", path, strerror(errno));
    return false;
}

/* ---- The calls ---- */

static Error read_time(Device *d, int64_t *utc_us, bool *trusted)
{
    (void)d;
    lock(&clock_lock);
    Clock c = clock_now;
    unlock(&clock_lock);

    /* A time set close to the end of the numbers stays there. */
    if (__builtin_add_overflow(pc_time_us(), c.difference_us, utc_us))
        *utc_us = INT64_MAX;
    *trusted = c.trusted;
    return OK;
}

static Error set_time(Device *d, int64_t utc_us)
{
    Clock wanted = { .trusted = true };

    (void)d;
    if (__builtin_sub_overflow(utc_us, pc_time_us(), &wanted.difference_us))
        return ERROR_BAD_REQUEST;
    lock(&clock_lock);
    bool saved = save(&wanted);
    if (saved)
        clock_now = wanted;
    unlock(&clock_lock);
    return saved ? OK : ERROR_NO_ANSWER;
}

void rtc_lose_time(void)
{
    lock(&clock_lock);
    clock_now = lost_clock();
    save(&clock_now); /* the log says if it can't; the time is lost anyway */
    unlock(&clock_lock);
}

/* ---- Start and stop ---- */

void rtc_init(void)
{
    lock_init(&clock_lock);
}

static Error start(void)
{
    lock(&clock_lock);
    const char *error = load(&clock_now);
    if (error) {
        /* The file stays as it is, for whoever wants to see what happened to it. */
        log_error("rtc", "the time is lost: cannot use %s/rtc: %s", folder_path(), error);
        clock_now = lost_clock();
    }
    unlock(&clock_lock);
    return device_add(&rtc_driver.common, "PC clock", NULL) ? OK : ERROR_NO_MEMORY;
}

static void stop(void) {} /* nothing runs by itself, and all is saved */

RtcDriver rtc_driver = {
    .common = { .part = { .name = "rtc" }, .type = DEVICE_RTC, .start = start, .stop = stop },
    .read = read_time,
    .set = set_time,
};
