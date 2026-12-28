/* The Nano's clock, through rtc.h. The argument says which part of the test: without one the
 * board has just been reset, "set" sets the time, and "kept" comes after a restart by software. */
#include "devices/rtc.h"

#include "build/tests.h"
#include "log.h"
#include "nano.h"
#include "test.h"

#define SECOND INT64_C(1000000)
#define YEAR_2000 (946684800 * SECOND)
#define NOON (1798372800 * SECOND) /* 2026-12-27 12:00 UTC */

static Device *current;

static void added_event(Device *d)
{
    current = d;
}

static void removed_event(Device *d, bool restarting)
{
    (void)restarting;
    CHECK(d == current);
    current = NULL;
}

static RtcEvents events = { .common = { DEVICE_RTC, added_event, removed_event } };

/* Whether the clock shows this time, or up to `late_us` more. */
static bool shows(int64_t utc_us, int64_t late_us, bool trusted)
{
    int64_t now;
    bool is_trusted;

    return rtc_read(current, &now, &is_trusted) == OK && is_trusted == trusted &&
           now >= utc_us && now - utc_us < late_us;
}

static int64_t read_clock(void)
{
    int64_t now = 0;
    bool trusted;

    CHECK(rtc_read(current, &now, &trusted) == OK);
    return now;
}

static void test_lost(void)
{
    CHECK(strcmp(current->name, "P4 clock") == 0);
    CHECK(shows(YEAR_2000, 10 * SECOND, false));
    CHECK(driver_restart(&rtc_driver.common) == OK && current);
    CHECK(shows(YEAR_2000, 10 * SECOND, false));
}

static void test_set(void)
{
    CHECK(rtc_set(current, NOON) == OK);
    CHECK(shows(NOON, SECOND, true));
}

static void test_speed(void)
{
    int64_t start = read_clock();
    uint64_t start_us = time_now_us();

    thread_sleep(2000);
    int64_t passed = read_clock() - start;
    int64_t difference = passed - (int64_t)(time_now_us() - start_us);
    CHECK(passed >= 2 * SECOND);
    CHECK(difference > -10000 && difference < 10000);
}

static void test_never_back(void)
{
    int64_t before = read_clock();
    int back = 0;

    for (int i = 0; i < 10000; i++) {
        int64_t now = read_clock();
        back += now < before;
        before = now;
    }
    CHECK(back == 0);
}

static void test_before_1970(void)
{
    int64_t before = read_clock();

    CHECK(rtc_set(current, -1) == ERROR_BAD_REQUEST);
    CHECK(shows(before, SECOND, true));
}

static void test_driver_restart(void)
{
    int64_t before = read_clock();

    CHECK(driver_restart(&rtc_driver.common) == OK && current);
    CHECK(shows(before, SECOND, true));
}

static void test_kept(void)
{
    int64_t now = read_clock();

    log_info("test", "%lld us since the time was set", (long long)(now - NOON));
    CHECK(shows(NOON, 20 * SECOND, true));
}

/* Not all the drivers: with the variables of all the tests, the internal RAM is too little for c6. */
static Driver *const only_this[] = { &rtc_driver.common, NULL };

void kernel_main(void)
{
    events_register(&events.common);
    drivers_start(only_this);
    CHECK(current != NULL);
    if (!current)
        test_end();
    if (strcmp(test_argument, "set") == 0) {
        test_set();
    } else if (strcmp(test_argument, "kept") == 0) {
        test_kept();
    } else {
        test_lost();
        test_set();
        test_speed();
        test_never_back();
        test_before_1970();
        test_driver_restart();
    }
    drivers_stop();
    CHECK(!current);
    test_end();
}
