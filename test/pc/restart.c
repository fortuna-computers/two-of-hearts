/* Restarts once. The first run leaves a mark in the folder; the second compares itself with it.
 * test/pc/emulator.sh runs it, with --dir. */
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <sys/file.h>
#include <unistd.h>

#include "database.h"
#include "driver.h"
#include "fs.h"
#include "kernel.h"
#include "log.h"
#include "module.h"
#include "pc.h"
#include "resolver.h"
#include "settings.h"
#include "test.h"

#define FIRST_RUN_MS 500

typedef struct {
    pid_t process;
    char options[1024];
} Mark;

static int open_in_folder(const char *name, int flags)
{
    char path[PATH_MAX];

    snprintf(path, sizeof path, "%s/%s", folder_path(), name);
    return open(path, flags | O_CLOEXEC, 0600);
}

static Mark describe_this_run(void)
{
    Mark mark = { .process = getpid() };
    int fd = open("/proc/self/cmdline", O_RDONLY | O_CLOEXEC);

    CHECK(fd >= 0 && read(fd, mark.options, sizeof mark.options) > 0);
    close(fd);
    return mark;
}

/* emulator.sh checks that they all come before the end. */
static void log_lines(const char *before)
{
    log_start();
    for (int i = 0; i < 100; i++)
        log_info("test", "%s %d", before, i);
}

/* With the card of the folder. */
static void start_modules(void)
{
    resolver_init();
    modules_init();
    drivers_start(platform_drivers);
    fs_start();
    settings_start();
}

static Database *open_audio(void)
{
    Database *db = NULL;

    CHECK(db_open("/dev/audio/settings", OPEN_WRITE, &db, NULL, 0) == OK);
    return db;
}

/* The volume is kept, and mute isn't. */
static void change_audio(void)
{
    Database *db = open_audio();

    CHECK(db_set_int(db, "volume", 33) == OK && db_set_bool(db, "mute", true) == OK && db_close(db) == OK);
}

static void check_audio(void)
{
    Database *db = open_audio();
    int64_t volume = 0;
    bool mute = true;

    CHECK(db_get_int(db, "volume", &volume) == OK && volume == 33);
    CHECK(db_get_bool(db, "mute", &mute) == OK && !mute && db_close(db) == OK);
}

static Database *open_keyboard(void)
{
    Database *db = NULL;

    CHECK(db_open("/dev/keyboard/settings", OPEN_WRITE, &db, NULL, 0) == OK);
    return db;
}

static void change_layout(void)
{
    Database *db = open_keyboard();

    CHECK(db_set_text(db, "layout", "us-intl") == OK && db_close(db) == OK);
}

static void check_layout(void)
{
    Database *db = open_keyboard();
    char layout[16] = "";

    CHECK(db_get_text(db, "layout", layout, sizeof layout, NULL) == OK && strcmp(layout, "us-intl") == 0);
    CHECK(db_close(db) == OK);
}

static Database *open_network(void)
{
    Database *db = NULL;

    CHECK(db_open("/net/settings", OPEN_WRITE, &db, NULL, 0) == OK);
    return db;
}

static void change_name(void)
{
    Database *db = open_network();

    CHECK(db_set_text(db, "name", "restarted-2") == OK && db_close(db) == OK);
}

static void check_name(void)
{
    Database *db = open_network();
    char name[64] = "";

    CHECK(db_get_text(db, "name", name, sizeof name, NULL) == OK && strcmp(name, "restarted-2") == 0);
    CHECK(db_close(db) == OK);
}

static Database *open_wifi(void)
{
    Database *db = NULL;

    CHECK(db_open("/net/wifi/known", OPEN_WRITE, &db, NULL, 0) == OK);
    return db;
}

static bool wifi_is(Database *db, const char *state)
{
    char got[16] = "";
    bool saved = false;

    return db_get_text(db, "Hearts/state", got, sizeof got, NULL) == OK && strcmp(got, state) == 0 &&
           db_get_bool(db, "Hearts/saved", &saved) == OK && saved;
}

/* One of the emulator's networks. */
static void join_wifi(void)
{
    Database *db = open_wifi();

    CHECK(db_set_empty(db, "Hearts", DB_OBJECT) == OK && db_set_text(db, "Hearts/password", "twoofhearts") == OK);
    CHECK(db_set_text(db, "Hearts/address", "10.0.0.7") == OK && db_set_int(db, "Hearts/prefix", 24) == OK);
    CHECK(db_flush(db) == OK);
    WAIT_SOON(wifi_is(db, "connected"));
    CHECK(wifi_is(db, "connected") && db_close(db) == OK);
}

/* By itself. */
static void check_wifi(void)
{
    Database *db = open_wifi();
    char address[20] = "";

    WAIT_SOON(wifi_is(db, "connected"));
    CHECK(wifi_is(db, "connected"));
    CHECK(db_get_text(db, "Hearts/address", address, sizeof address, NULL) == OK && strcmp(address, "10.0.0.7") == 0);
    CHECK(db_close(db) == OK);
}

static void first_run(void)
{
    Mark mark = describe_this_run();
    int fd = open_in_folder("mark", O_WRONLY | O_CREAT);

    CHECK(fd >= 0 && write(fd, &mark, sizeof mark) == sizeof mark);
    thread_sleep(FIRST_RUN_MS);
    log_lines("restart");
    start_modules();
    settings_save_int("test/number", 42); /* it would wait for 2 seconds */
    change_audio();
    change_layout();
    change_name();
    join_wifi();
    kernel_restart();
}

static void second_run(int fd)
{
    Mark now = describe_this_run(), before;

    CHECK(time_now_us() < FIRST_RUN_MS * 1000);
    CHECK(read(fd, &before, sizeof before) == sizeof before);
    CHECK(now.process == before.process);
    CHECK(memcmp(now.options, before.options, sizeof now.options) == 0);

    /* Opened again, the lock file counts as someone else, even in the same process. */
    int lock_fd = open_in_folder("lock", O_RDWR);
    CHECK(lock_fd >= 0);
    CHECK(flock(lock_fd, LOCK_EX | LOCK_NB) < 0 && errno == EWOULDBLOCK);
    log_lines("stop");
    start_modules();
    CHECK(settings_int("test/number", 0) == 42);
    check_audio();
    check_layout();
    check_name();
    check_wifi();
    kernel_stop();
    exit(atomic_load(&test_failures) != 0); /* not test_end, which would send what waits */
}

void kernel_main(void)
{
    int fd = open_in_folder("mark", O_RDONLY);

    if (fd < 0)
        first_run();
    else
        second_run(fd);
}
