/* A restart through /dev/power, on the board. The argument says which part of the test: "restart" sets
 * the time and restarts, and "kept" comes after it. In "program", a program restarts the board.
 * "off" turns it off, and looks at the screen afterwards. */
#include "build/tests.h"
#include "database.h"
#include "devices/graphics.h"
#include "driver.h"
#include "kernel.h"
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

/* ---- Off ---- */

static Framebuffer framebuffer;
static GraphicsMode mode;

static bool has_mode(void)
{
    Device *d = graphics_driver.common.state.devices;
    unsigned pictures;

    return d && graphics_current_mode(d, &mode, &pictures, &framebuffer) == OK && framebuffer.pixels;
}

/* After the message. Nothing else runs, and what fails can only be said by a crash. */
static void look_at_message(void)
{
    const size_t size = (size_t)mode.width * mode.height;
    size_t lit = 0;

    CHECK(graphics_driver.crash_write_text(0, 0, NULL, 0) == OK); /* the text mode works */
    for (size_t i = 0; i < size; i++)
        lit += framebuffer.pixels[i] != 0;
    CHECK(lit > 500 && lit < size / 20); /* two lines */
    if (atomic_load(&test_failures))
        kernel_crash("%d checks failed, %u pixels", atomic_load(&test_failures), (unsigned)lit);
}

static void turn_off(void)
{
    Stream *power;

    WAIT_SOON(has_mode());
    CHECK(has_mode());
    if (atomic_load(&test_failures))
        test_end();
    message_shown_for_test = look_at_message;
    CHECK(stream_open("/dev/power", OPEN_WRITE, &power, 0) == OK);
    CHECK(stream_write(power, "off\n", 4, NULL, 0) == OK);
    thread_sleep(10000);
    CHECK(!"it turned off");
}

static Driver *const only_rtc[] = { &rtc_driver.common, NULL };

void kernel_main(void)
{
    Stream *power;

    resolver_init();
    modules_init();
    /* These two are checked with everything running; the others need only the clock. */
    bool all = strcmp(test_argument, "restart") == 0 || strcmp(test_argument, "off") == 0;
    drivers_start(all ? platform_drivers : only_rtc);
    if (strcmp(test_argument, "restart") == 0) {
        set_clock();
        CHECK(stream_open("/dev/power", OPEN_WRITE, &power, 0) == OK);
        CHECK(stream_write(power, "restart\n", 8, NULL, 0) == OK);
        thread_sleep(10000);
        CHECK(!"it restarted");
    } else if (strcmp(test_argument, "off") == 0) {
        turn_off();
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
