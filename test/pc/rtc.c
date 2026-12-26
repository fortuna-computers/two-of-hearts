/* The emulator's clock, through rtc.h. A restart of the driver stands for turning the computer
 * off and on. */
#include "devices/rtc.h"

#include <limits.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "log.h"
#include "pc.h"
#include "test.h"

#define SECOND INT64_C(1000000)
#define YEAR_2000 (946684800 * SECOND)
#define YEAR_2001 (978307200 * SECOND)

static Device *current;
static char path[PATH_MAX];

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

static int64_t pc_time(void)
{
    struct timespec t;

    clock_gettime(CLOCK_REALTIME, &t);
    return t.tv_sec * SECOND + t.tv_nsec / 1000;
}

/* Whether the clock shows this time, or up to 5 s more on a busy PC. */
static bool shows(int64_t utc_us, bool trusted)
{
    int64_t now;
    bool is_trusted;

    return rtc_read(current, &now, &is_trusted) == OK && is_trusted == trusted &&
           now >= utc_us && now - utc_us < 5 * SECOND;
}

static bool off_and_on(void)
{
    return driver_restart(&rtc_driver.common) == OK && current;
}

static void write_file(const char *text)
{
    FILE *file = fopen(path, "w");

    CHECK(file && fputs(text, file) >= 0 && fclose(file) == 0);
}

static int count_errors(void)
{
    static char log[64 * 1024 + 1];
    int count = 0;

    log[log_read(log, sizeof log - 1)] = '\0';
    for (const char *at = log; (at = strstr(at, "rtc: ERROR: ")); at++)
        count++;
    return count;
}

static void test_new(void)
{
    CHECK(strcmp(current->name, "PC clock") == 0);
    CHECK(shows(pc_time(), true));
    CHECK(access(path, F_OK) < 0);
}

static void test_set(void)
{
    int64_t before = pc_time(), first, second;
    bool trusted;

    CHECK(rtc_set(current, YEAR_2001) == OK);
    CHECK(shows(YEAR_2001, true));
    CHECK(rtc_read(current, &first, &trusted) == OK);
    thread_sleep(20);
    CHECK(rtc_read(current, &second, &trusted) == OK && second - first >= 20000);
    CHECK(off_and_on() && shows(second, true));
    CHECK(pc_time() >= before && pc_time() - before < 5 * SECOND);

    CHECK(rtc_set(current, -1000 * SECOND) == OK && shows(-1000 * SECOND, true));
    CHECK(off_and_on() && shows(-1000 * SECOND, true));
}

static void test_limits(void)
{
    int64_t now;
    bool trusted;

    CHECK(rtc_set(current, INT64_MAX) == OK);
    thread_sleep(1);
    CHECK(rtc_read(current, &now, &trusted) == OK && now == INT64_MAX && trusted);
    CHECK(rtc_set(current, YEAR_2001) == OK);
    CHECK(rtc_set(current, INT64_MIN) == ERROR_BAD_REQUEST);
    CHECK(shows(YEAR_2001, true));
}

static void test_lose_time(void)
{
    rtc_lose_time();
    CHECK(shows(YEAR_2000, false));
    CHECK(off_and_on() && shows(YEAR_2000, false));
    CHECK(rtc_set(current, YEAR_2001) == OK && shows(YEAR_2001, true));
    CHECK(off_and_on() && shows(YEAR_2001, true));
}

static void test_bad_file(void)
{
    static const char *const bad[] = {
        "", "junk\n", "12\n", "12 maybe\n", "12 trusted", "12 trusted\nmore",
        "99999999999999999999 trusted\n",
    };

    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        int errors = count_errors();

        write_file(bad[i]);
        CHECK(off_and_on() && shows(YEAR_2000, false));
        CHECK(count_errors() == errors + 1);
    }
    /* It isn't rewritten until the time is set. */
    CHECK(off_and_on() && shows(YEAR_2000, false));
    CHECK(rtc_set(current, YEAR_2001) == OK);
    CHECK(off_and_on() && shows(YEAR_2001, true));
}

static void test_cannot_save(void)
{
    int errors = count_errors();

    if (geteuid() == 0)
        return; /* root may write everywhere */
    CHECK(chmod(folder_path(), 0500) == 0);
    CHECK(rtc_set(current, YEAR_2000) == ERROR_NO_ANSWER);
    CHECK(chmod(folder_path(), 0700) == 0);
    CHECK(count_errors() == errors + 1);
    CHECK(shows(YEAR_2001, true));
}

static void test_file_deleted(void)
{
    CHECK(unlink(path) == 0);
    CHECK(off_and_on() && shows(pc_time(), true));
}

void kernel_main(void)
{
    snprintf(path, sizeof path, "%s/rtc", folder_path());
    events_register(&events.common);
    drivers_start(platform_drivers);
    test_new();
    test_set();
    test_limits();
    test_lose_time();
    test_bad_file();
    test_cannot_save();
    test_file_deleted();
    drivers_stop();
    CHECK(!current);
    test_end();
}
