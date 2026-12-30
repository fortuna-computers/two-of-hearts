/* Kshell's date, with a clock chip of the test's own. */
#include "clock.h"
#include "devices/rtc.h"
#include "kshell/output.h"
#include "module.h"
#include "resolver.h"

#define SECOND INT64_C(1000000)
#define HOUR (3600 * SECOND)
#define NOON (1798372800 * SECOND) /* 2026-12-27 12:00 UTC */
#define NOT_A_DATE "!not a date; such as 2026-12-28 14:30\n"

/* ---- The chip. The time in it stands still ---- */

static int64_t chip_time = NOON;
static Error chip_error; /* its answer to who sets it */

static Error read_chip(Device *d, int64_t *utc_us, bool *trusted)
{
    (void)d;
    *utc_us = chip_time;
    *trusted = false;
    return OK;
}

static Error set_chip(Device *d, int64_t utc_us)
{
    (void)d;
    if (chip_error == OK)
        chip_time = utc_us;
    return chip_error;
}

static Error start_chip(void);
static void stop_chip(void) {}

static RtcDriver chip = {
    .common = { .part = { .name = "chip" }, .type = "rtc", .start = start_chip, .stop = stop_chip },
    .read = read_chip,
    .set = set_chip,
};

static Error start_chip(void)
{
    return device_add(&chip.common, "fake clock", NULL) ? OK : ERROR_NO_MEMORY;
}

/* ---- The tests ---- */

/* The time goes on, so of what is shown only the minutes are compared: each time that is set
 * begins one. */
#define SHOWS(command, minute) do { \
        PRINTS(command, NULL); \
        CHECK(printed(minute)); \
        CHECK(!printed("nobody")); \
    } while (0)

static void test_not_trusted(void)
{
    PRINTS("date", NULL);
    CHECK(printed("2026-12-27 12:00:"));
    CHECK(printed("\nnobody has set it since the start\n"));
}

static void test_set(void)
{
    SHOWS("date 2026-12-28 14:30", "2026-12-28 14:30:");
    CHECK(chip_time == NOON + 26 * HOUR + 1800 * SECOND);
    SHOWS("date", "2026-12-28 14:30:");
    SHOWS("date 2026-12-28 14:30:05", "2026-12-28 14:30:");
    CHECK(chip_time == NOON + 26 * HOUR + 1805 * SECOND);
    SHOWS("date 2028-02-29 00:00", "2028-02-29 00:00:");
}

/* The day in UTC is another one. */
static void test_zones(void)
{
    clock_set_zone(-180);
    SHOWS("date 2026-12-26 22:30", "2026-12-26 22:30:");
    CHECK(chip_time == NOON - 10 * HOUR - 1800 * SECOND); /* 01:30 of the 27th */
    clock_set_zone(330);
    SHOWS("date", "2026-12-27 07:00:");
    SHOWS("date 2027-01-01 02:00", "2027-01-01 02:00:");
    CHECK(chip_time == NOON + 104 * HOUR + 1800 * SECOND); /* 20:30 of the 31st */
    clock_set_zone(0);
    SHOWS("date", "2026-12-31 20:30:");
}

static void test_refused(void)
{
    static const char *const bad[] = {
        "2026-02-30 10:00", "2027-02-29 10:00", "2026-13-01 10:00", "2026-12-28 24:00",
        "2026-12-28 14:60", "2026-12-28 14:30:60", "2026-12-28 14", "2026-12-28 14:3",
        "2026-12-28 14:-1", "2026-12-28 14:30:05Z", "2026-12-28 14:30:05.5", "26-12-28 14:30",
        "2026-12-28x 14:30", "today noon", "\"\" \"\"", "14:30 2026-12-28",
        "1969-12-31 23:59", "0000-01-01 00:00",
    };
    int64_t before = chip_time;
    char command[64];

    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        snprintf(command, sizeof command, "date %s", bad[i]);
        PRINTS(command, NOT_A_DATE);
    }
    PRINTS("date 2026-12-28", "!usage: date [DATE] [TIME]\n");
    PRINTS("date \"2026-12-28 14:30\"", "!usage: date [DATE] [TIME]\n");
    PRINTS("date 2026-12-28 14:30 UTC", "!usage: date [DATE] [TIME]\n");
    CHECK(chip_time == before);

    clock_set_zone(330); /* still 1969 in UTC */
    PRINTS("date 1970-01-01 05:29", NOT_A_DATE);
    clock_set_zone(0);
    SHOWS("date", "2026-12-31 20:30:");
}

static void test_chip_refuses(void)
{
    char wanted[128];

    chip_error = ERROR_NO_ANSWER;
    snprintf(wanted, sizeof wanted, "!/dev/clock: %s\n", error_text(chip_error));
    PRINTS("date 2030-01-01 00:00", wanted);
    chip_error = OK;
    SHOWS("date", "2026-12-31 20:30:");
}

void kernel_main(void)
{
    static Driver *const drivers[] = { &chip.common, NULL };

    resolver_init();
    modules_init();
    drivers_start(drivers);
    test_not_trusted();
    test_set();
    test_zones();
    test_refused();
    test_chip_refuses();
    drivers_stop();
    test_end();
}
