/* Three restarts: through /dev/power, through it twice at once, and through it together with
 * kernel_restart. Each run counts itself in a file, and the time that the first one set must still be
 * there. test/pc/emulator.sh runs it, with --dir, and counts the restarts. */
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <unistd.h>

#include "database.h"
#include "driver.h"
#include "kernel.h"
#include "log.h"
#include "module.h"
#include "pc.h"
#include "stream.h"
#include "test.h"

#define YEAR_2001 (978307200 * INT64_C(1000000))
#define LATE_US (60 * INT64_C(1000000)) /* for all the runs, on a busy PC */
#define STACK 16384

static int count_run(void)
{
    char path[PATH_MAX], run = '0';

    snprintf(path, sizeof path, "%s/run", folder_path());
    int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    CHECK(fd >= 0 && read(fd, &run, 1) >= 0);
    CHECK(pwrite(fd, &(char){ (char)(run + 1) }, 1, 0) == 1);
    close(fd);
    return run - '0';
}

static void set_clock(void)
{
    Database *db;

    CHECK(db_open("/dev/clock", OPEN_WRITE, &db, NULL, 0) == OK);
    CHECK(db_set_int(db, "time_us", YEAR_2001) == OK && db_close(db) == OK);
}

static void check_clock(void)
{
    Database *db;
    int64_t time = 0;
    bool trusted = false;

    CHECK(db_open("/dev/clock", OPEN_READ, &db, NULL, 0) == OK);
    CHECK(db_get_int(db, "time_us", &time) == OK && time >= YEAR_2001 && time < YEAR_2001 + LATE_US);
    CHECK(db_get_bool(db, "trusted", &trusted) == OK && trusted);
    CHECK(db_close(db) == OK);
}

static void ask_power(void *word)
{
    Stream *stream;

    CHECK(stream_open("/dev/power", OPEN_WRITE, &stream, 0) == OK);
    CHECK(stream_write(stream, word, strlen(word), NULL, FOREVER) == OK);
    for (;;)
        thread_sleep(FOREVER);
}

static void ask_in_thread(char *word)
{
    CHECK(thread_create("ask", ask_power, word, STACK, PRIORITY_NORMAL) != NULL);
}

void kernel_main(void)
{
    int run = count_run();

    log_start();
    resolver_init();
    modules_init();
    drivers_start(platform_drivers);
    if (run == 0)
        set_clock();
    check_clock();
    if (run == 3 || atomic_load(&test_failures)) {
        kernel_stop();
        exit(atomic_load(&test_failures) != 0);
    }
    ask_in_thread("restart");
    if (run == 1)
        ask_in_thread("restart\n");
    if (run == 2)
        kernel_restart();
    thread_sleep(SOON_US / 1000);
    exit(1);
}
