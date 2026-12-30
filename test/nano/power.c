/* A restart through /dev/power, on the board. The argument says which part of the test: "restart" sets
 * the time and restarts, and "kept" comes after it. In "program", a program restarts the board. */
#include "build/tests.h"
#include "database.h"
#include "driver.h"
#include "log.h"
#include "module.h"
#include "nano.h"
#include "process.h"
#include "stream.h"
#include "test.h"

#define SECOND INT64_C(1000000)
#define NOON (1798372800 * SECOND) /* 2026-12-27 12:00 UTC */

static void set_clock(void)
{
    Database *db;

    CHECK(db_open("/dev/clock", OPEN_WRITE, &db, NULL, 0) == OK);
    CHECK(db_set_int(db, "time_us", NOON) == OK && db_close(db) == OK);
}

static void check_clock(void)
{
    Database *db;
    int64_t time = 0;
    bool trusted = false;

    CHECK(db_open("/dev/clock", OPEN_READ, &db, NULL, 0) == OK);
    CHECK(db_get_int(db, "time_us", &time) == OK && time >= NOON && time < NOON + 20 * SECOND);
    CHECK(db_get_bool(db, "trusted", &trusted) == OK && trusted);
    CHECK(db_close(db) == OK);
    log_info("test", "%lld us since the time was set", (long long)(time - NOON));
}

static void run_restart(void)
{
    size_t size;
    int number;
    void *file = program_file("restart", &size);

    CHECK(process_start_file("restart", file, size, NULL, NULL, NULL, &number) == CODE_OK);
    mem_free(file);
}

static Driver *const only_rtc[] = { &rtc_driver.common, NULL };

void kernel_main(void)
{
    Stream *power;

    resolver_init();
    modules_init();
    /* The restart is checked with everything running; the others need only the clock. */
    drivers_start(strcmp(test_argument, "restart") == 0 ? platform_drivers : only_rtc);
    if (strcmp(test_argument, "restart") == 0) {
        set_clock();
        CHECK(stream_open("/dev/power", OPEN_WRITE, &power, 0) == OK);
        CHECK(stream_write(power, "restart\n", 8, NULL, 0) == OK);
        thread_sleep(10000);
        CHECK(!"it restarted");
    } else if (strcmp(test_argument, "program") == 0) {
        run_restart();
        thread_sleep(10000);
        CHECK(!"it restarted");
    } else {
        check_clock();
    }
    drivers_stop();
    test_end();
}
