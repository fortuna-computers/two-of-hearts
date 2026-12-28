/* The clock: the chip's own, which goes on through a restart by software. A reset or a power cut
 * erases it.
 * Full description: doc/internals/nano.md "The clock" */
#include "devices/rtc.h"

#include <sys/time.h>

#include "log.h"
#include "nano.h"
#include "platform.h"
#include "soc/lp_system_reg.h"
#include "soc/soc.h"

#define SECOND_US INT64_C(1000000)

/* What a clock that lost its time shows: 2000-01-01 00:00 UTC. */
#define LOST_TIME_US (946684800 * SECOND_US)

/* This register has SET_MARK if the time was set. It is erased together with the time: IDF keeps
 * that in the registers 2 and 3 of the same group (RTC_BOOT_TIME_*_REG). The ROM and IDF use all
 * from 1 on (rom/rtc.h), but not this one. */
#define MARK_REG LP_SYSTEM_REG_LP_STORE0_REG
#define SET_MARK 0x54494D45 /* "TIME"; what is there after a reset is never this */

static Lock clock_lock; /* covers the clock and its mark */

/* ---- With the lock held ---- */

static bool was_set(void)
{
    return REG_READ(MARK_REG) == SET_MARK;
}

static int64_t get_clock(void)
{
    struct timeval t;

    gettimeofday(&t, NULL);
    return t.tv_sec * SECOND_US + t.tv_usec;
}

static void set_clock(int64_t utc_us)
{
    struct timeval t = { .tv_sec = utc_us / SECOND_US, .tv_usec = utc_us % SECOND_US };

    settimeofday(&t, NULL);
}

/* ---- The calls ---- */

static Error read_time(Device *d, int64_t *utc_us, bool *trusted)
{
    (void)d;
    lock(&clock_lock);
    *utc_us = get_clock();
    *trusted = was_set();
    unlock(&clock_lock);
    return OK;
}

static Error set_time(Device *d, int64_t utc_us)
{
    (void)d;
    if (utc_us < 0)
        return ERROR_BAD_REQUEST; /* IDF counts without a sign */
    lock(&clock_lock);
    /* A restart in between leaves the time lost, not wrong. */
    REG_WRITE(MARK_REG, 0);
    set_clock(utc_us);
    REG_WRITE(MARK_REG, SET_MARK);
    unlock(&clock_lock);
    return OK;
}

/* ---- Start and stop ---- */

void rtc_driver_init(void)
{
    lock_init(&clock_lock);
}

static Error start(void)
{
    lock(&clock_lock);
    bool lost = !was_set();
    /* Later than that, it has gone on since an earlier start. */
    if (lost && get_clock() < LOST_TIME_US)
        set_clock(LOST_TIME_US);
    unlock(&clock_lock);
    if (lost)
        log_info("rtc", "the time is lost, until it is set");
    return device_add(&rtc_driver.common, "P4 clock", NULL) ? OK : ERROR_NO_MEMORY;
}

static void stop(void) {} /* the clock goes on by itself */

RtcDriver rtc_driver = {
    .common = { .part = { .name = "rtc" }, .type = DEVICE_RTC, .start = start, .stop = stop },
    .read = read_time,
    .set = set_time,
};
