/* Turning the computer off, with everything running. TEST_CASE says how:
 *   file     through /dev/power, with a file written just before
 *   twice    twice at once
 *   restart  together with kernel_restart. If that one wins, the next run only turns off
 *   MS       then Ctrl-C comes, after so many milliseconds
 * test/pc/emulator.sh runs it, with --dir, and looks at how it ends. */
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdlib.h>
#include <unistd.h>

#include "block.h"
#include "kernel.h"
#include "log.h"
#include "pc.h"
#include "stream.h"
#include "test.h"

static void ask_off(void)
{
    Stream *power;

    CHECK(stream_open("/dev/power", OPEN_WRITE, &power, 0) == OK);
    CHECK(stream_write(power, "off\n", 4, NULL, 0) == OK);
    CHECK(stream_close(power) == OK);
}

/* 100000 times "x", which the emulator would save only later. It stays open. */
static void write_file(void)
{
    static char data[100000];
    Block *file;
    size_t done;

    memset(data, 'x', sizeof data);
    CHECK(block_open("/sd/file", OPEN_WRITE | OPEN_NEW, &file) == OK);
    CHECK(block_write(file, 0, data, sizeof data, &done) == OK && done == sizeof data);
}

static bool is_first_run(void)
{
    char path[PATH_MAX];

    snprintf(path, sizeof path, "%s/mark", folder_path());
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd >= 0)
        close(fd);
    return fd >= 0;
}

void kernel_main(void)
{
    const char *how = getenv("TEST_CASE");

    log_start();
    kernel_start(platform_drivers);
    if (strcmp(how, "file") == 0)
        write_file();
    ask_off();
    if (strcmp(how, "twice") == 0) {
        ask_off();
    } else if (strcmp(how, "restart") == 0) {
        if (is_first_run())
            kernel_restart();
    } else if (strcmp(how, "file") != 0) {
        usleep((useconds_t)atoi(how) * 1000);
        kill(getpid(), SIGINT);
    }
    if (atomic_load(&test_failures))
        exit(1);
}
