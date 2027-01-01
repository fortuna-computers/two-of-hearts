/* /dev/clock, /dev/power, /dev/random and /dev/null, with a clock chip of the test's own. A restart
 * through /dev/power is in test/pc/power.c and test/nano/power.c. */
#include "database-values.h"

#include "clock.h"
#include "devices/rtc.h"
#include "module.h"
#include "stream.h"

#define SECOND INT64_C(1000000)
#define YEAR_2000 (946684800 * SECOND)
#define NOON (1798372800 * SECOND) /* 2026-12-27 12:00 UTC */
#define NOON_TEXT "2026-12-27T12:00:00.000000Z"
#define LAST (INT64_C(253402300800) * SECOND - 1)
#define LATE_US (20 * SECOND) /* a busy PC */

/* ---- The chip. The time in it stands still ---- */

static Device *device; /* or NULL */
static int64_t chip_time = YEAR_2000;
static bool chip_trusted;
static Error chip_error; /* its answer */
static int chip_reads, chip_sets;

static Error read_chip(Device *d, int64_t *utc_us, bool *trusted)
{
    (void)d;
    chip_reads++;
    *utc_us = chip_time;
    *trusted = chip_trusted;
    return chip_error;
}

static Error set_chip(Device *d, int64_t utc_us)
{
    (void)d;
    chip_sets++;
    if (chip_error != OK)
        return chip_error;
    chip_time = utc_us;
    chip_trusted = true;
    return OK;
}

static Error start_chip(void);
static void stop_chip(void) {}

static RtcDriver chip = {
    .common = { .part = { .name = "chip" }, .type = "rtc", .start = start_chip, .stop = stop_chip },
    .read = read_chip,
    .set = set_chip,
};

static void add_chip(void)
{
    device = device_add(&chip.common, "fake clock", NULL);
    CHECK(device != NULL);
}

static void remove_chip(void)
{
    device_remove(device);
    device = NULL;
}

static bool chip_at_start; /* or none is found */

static Error start_chip(void)
{
    if (chip_at_start)
        add_chip();
    return OK;
}

/* ---- Help ---- */

static Database *clock_db;

/* This time, or a little later. */
static bool is_near(int64_t time, int64_t expected)
{
    return time >= expected && time - expected < LATE_US;
}

static bool shows(int64_t expected, bool trusted)
{
    bool is_trusted = !trusted;

    return is_near(int_of(clock_db, "time_us"), expected) && is_near(clock_now(), expected) &&
           db_get_bool(clock_db, "trusted", &is_trusted) == OK && is_trusted == trusted;
}

static int64_t shown_as_text(void)
{
    char text[DATE_SIZE];
    int64_t time = -1;

    CHECK(db_get_text(clock_db, "time", text, sizeof text, NULL) == OK);
    CHECK(folder_date_from_text(text, &time));
    return time;
}

static Error set_number(int64_t time)
{
    Error e = db_set_int(clock_db, "time_us", time);

    if (e == OK)
        e = db_flush(clock_db);
    db_undo(clock_db);
    return e;
}

static Error set_text(const char *time)
{
    Error e = db_set_text(clock_db, "time", time);

    if (e == OK)
        e = db_flush(clock_db);
    db_undo(clock_db);
    return e;
}

static Error open_error(const char *path, unsigned how)
{
    OpenResource *open;
    Error e = resolver_open(path, how, &open);

    if (e == OK)
        resolver_close(open);
    return e;
}

/* Straight to the module, since the database calls refuse some of it by themselves. */
static Error update(const DbChange *changes)
{
    OpenResource *open;
    Resource *resource;

    CHECK(resolver_open("/dev/clock", OPEN_WRITE, &open) == OK);
    CHECK(resolver_begin(open, &resource) == OK);
    Error e = resource->update(resource, changes);
    resolver_end(open);
    resolver_close(open);
    return e;
}

/* ---- The clock ---- */

static void test_before_any_chip(void)
{
    CHECK(shows(CLOCK_UNKNOWN, false));
    int64_t before = clock_now();
    thread_sleep(20);
    CHECK(clock_now() - before >= 20000);
}

static void test_listing(void)
{
    static const char *const names[] = { "time", "time_us", "uptime", "trusted" };
    static const DbType types[] = { DB_TEXT, DB_INT, DB_INT, DB_BOOL };
    char name[32], text[DATE_SIZE];
    DbValue value = { .text = text, .text_size = sizeof text };
    Keys *keys;
    int count = 0;

    CHECK(db_keys_start(clock_db, "", &keys) == OK);
    while (count < 4 && db_keys_next(keys, name, sizeof name, &value) == OK) {
        CHECK(strcmp(name, names[count]) == 0 && value.type == types[count]);
        value.text_size = sizeof text;
        count++;
    }
    CHECK(count == 4 && db_keys_next(keys, name, sizeof name, &value) == ERROR_KEYS_END);
    db_keys_end(keys);
    CHECK(type_error(clock_db, "x") == ERROR_NOT_FOUND);
    CHECK(type_error(clock_db, "time/x") == ERROR_NOT_FOUND);
}

/* Without a chip, or with one that must follow. */
static void test_setting(void)
{
    CHECK(set_number(NOON) == OK && shows(NOON, true));
    CHECK(is_near(shown_as_text(), NOON));

    int64_t uptime = int_of(clock_db, "uptime");
    CHECK(set_text("2001-01-01T00:00:00Z") == OK && shows(978307200 * SECOND, true));
    CHECK(is_near(int_of(clock_db, "uptime"), uptime));
    uptime = int_of(clock_db, "uptime");
    CHECK(is_near((int64_t)time_now_us(), uptime));

    CHECK(set_text("1970-01-01T00:00:00Z") == OK && shows(0, true));
    CHECK(set_number(0) == OK && shows(0, true));
    CHECK(set_number(LAST) == OK && clock_now() >= LAST); /* it goes on, and the text stops there */
    CHECK(shown_as_text() == LAST);
    CHECK(set_text(NOON_TEXT) == OK && shows(NOON, true));
}

#define INT(number) { .type = DB_INT, .integer = (number) }
#define TEXT(words) { .type = DB_TEXT, .text = (words) }

#define SET(name, ...) { .action = DB_SET, .key = (name), .value = __VA_ARGS__ }

static void test_refusals(void)
{
    static const struct {
        DbChange changes[3];
        Error error;
    } wrong[] = {
        { { SET("x", INT(1)) }, ERROR_NOT_FOUND },
        { { SET("time/x", INT(1)) }, ERROR_NOT_FOUND },
        { { SET("uptime", INT(1)) }, ERROR_NOT_SUPPORTED },
        { { SET("trusted", { .type = DB_BOOL, .boolean = false }) }, ERROR_NOT_SUPPORTED },
        { { SET("time", INT(1)) }, ERROR_BAD_REQUEST },
        { { SET("time_us", TEXT("1")) }, ERROR_BAD_REQUEST },
        { { SET("time_us", { .type = DB_DECIMAL, .decimal = 1 }) }, ERROR_BAD_REQUEST },
        { { SET("time", TEXT("")) }, ERROR_BAD_REQUEST },
        { { SET("time", TEXT("today")) }, ERROR_BAD_REQUEST },
        { { SET("time", TEXT("2026-02-30T00:00:00Z")) }, ERROR_BAD_REQUEST },
        { { SET("time", TEXT("1969-12-31T23:59:59.999999Z")) }, ERROR_BAD_REQUEST },
        { { SET("time_us", INT(-1)) }, ERROR_BAD_REQUEST },
        { { SET("time_us", INT(INT64_MIN)) }, ERROR_BAD_REQUEST },
        { { SET("time_us", INT(LAST + 1)) }, ERROR_BAD_REQUEST },
        { { SET("time_us", INT(INT64_MAX)) }, ERROR_BAD_REQUEST },
        { { { .action = DB_REMOVE, .key = "time" } }, ERROR_BAD_REQUEST },
        { { { .action = DB_MOVE, .key = "time", .new_key = "x" } }, ERROR_BAD_REQUEST },
        { { SET("time", TEXT("2001-01-01T00:00:00Z")), SET("time_us", INT(5)) },
          ERROR_BAD_REQUEST },
        { { SET("time_us", INT(5)), SET("uptime", INT(5)) }, ERROR_NOT_SUPPORTED },
        { { SET("time_us", INT(5)), SET("x", INT(5)) }, ERROR_NOT_FOUND },
    };

    CHECK(set_number(NOON) == OK);
    int sets = chip_sets;
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        Error e = update(wrong[i].changes);

        if (e != wrong[i].error) {
            char text[80];

            snprintf(text, sizeof text, "refusal %u: %s\n", (unsigned)i, error_text(e));
            test_print(text);
        }
        CHECK(e == wrong[i].error);
    }
    CHECK(update((DbChange[]){ { 0 } }) == OK);
    CHECK(chip_sets == sets && shows(NOON, true));

    CHECK(db_set_int(clock_db, "uptime", 5) == OK && db_flush(clock_db) == ERROR_NOT_SUPPORTED);
    db_undo(clock_db);
    Database *reader = open_db("/dev/clock", OPEN_READ);
    CHECK(db_set_int(reader, "time_us", 5) == ERROR_FILE_READ_ONLY && db_close(reader) == OK);
    CHECK(shows(NOON, true));
}

/* Takes the message, if there is one. */
static bool heard(Stream *stream)
{
    return stream_read(stream, NULL, 0, NULL, 0) == OK;
}

static void test_subscribers(void)
{
    static const char *const keys[] = { "time", "time_us", "trusted", "uptime" };
    Stream *changes[4];

    for (int i = 0; i < 4; i++)
        CHECK(db_subscribe(clock_db, keys[i], &changes[i]) == OK);
    CHECK(!heard(changes[0]) && !heard(changes[1]) && !heard(changes[2]));
    CHECK(set_number(NOON) == OK);
    CHECK(heard(changes[0]) && heard(changes[1]) && heard(changes[2]) && !heard(changes[3]));
    CHECK(set_text(NOON_TEXT) == OK);
    CHECK(heard(changes[0]) && heard(changes[1]) && heard(changes[2]) && !heard(changes[3]));
    CHECK(set_number(-1) == ERROR_BAD_REQUEST && !heard(changes[0]) && !heard(changes[1]));
    for (int i = 0; i < 4; i++)
        CHECK(stream_close(changes[i]) == OK);
}

static void test_chip(void)
{
    /* It lost its time, and is read only once. */
    add_chip();
    CHECK(chip_reads == 1 && shows(YEAR_2000, false));
    chip_time = NOON;
    CHECK(shows(YEAR_2000, false) && chip_reads == 1);

    int sets = chip_sets;
    CHECK(set_number(NOON) == OK && shows(NOON, true));
    CHECK(chip_sets == sets + 1 && chip_time == NOON && chip_trusted);
    test_setting();
    test_refusals();

    /* It can't be set: nothing changes. */
    chip_error = ERROR_NO_ANSWER;
    CHECK(set_number(5) == ERROR_NO_ANSWER && set_text("2001-01-01T00:00:00Z") == ERROR_NO_ANSWER);
    CHECK(chip_time == NOON && shows(NOON, true));

    /* It goes away: the kernel goes on alone. It comes back: it is read again, unless it can't be. */
    remove_chip();
    CHECK(shows(NOON, true));
    add_chip();
    CHECK(chip_reads == 2 && shows(NOON, true));
    remove_chip();
    chip_error = OK;
    chip_time = -5;
    add_chip();
    CHECK(chip_reads == 3 && shows(NOON, true)); /* an impossible time */
    remove_chip();
    chip_time = YEAR_2000;
    add_chip();
    CHECK(chip_reads == 4 && shows(YEAR_2000, true));

    chip_time = NOON;
    chip_at_start = true;
    device = NULL; /* the restart removes it */
    CHECK(driver_restart(&chip.common) == OK && device);
    CHECK(chip_reads == 5 && shows(NOON, true));

    /* A second one is left alone. */
    Device *first = device;
    add_chip();
    CHECK(chip_reads == 5);
    remove_chip();
    CHECK(set_number(YEAR_2000) == OK && chip_time == YEAR_2000);
    device = first;
    remove_chip();
    CHECK(set_number(NOON) == OK && chip_time == YEAR_2000 && shows(NOON, true));
}

static void test_file_date(void)
{
    Stream *file;
    Details details;

    CHECK(set_number(NOON) == OK);
    CHECK(stream_open("/tmp/dated", OPEN_WRITE | OPEN_CREATE, &file, 0) == OK);
    CHECK(stream_write(file, "x", 1, NULL, 0) == OK);
    CHECK(stream_info(file, &details) == OK && is_near(details.changed, NOON));
    CHECK(stream_close(file) == OK);
}

/* ---- The streams ---- */

static Stream *open_stream(const char *path, unsigned how)
{
    Stream *stream = NULL;

    CHECK(stream_open(path, how, &stream, 0) == OK && stream);
    if (!stream)
        test_end();
    return stream;
}

static void test_power(void)
{
    static const char *const wrong[] = {
        "", "r", "restar", "restart ", "restart\n\n", " restart", "RESTART", "Restart\n", "reboot!", "\n",
        "of", "OFF", "off ", "off\n\n", " off", "offrestart",
    };
    Stream *stream = open_stream("/dev/power", OPEN_WRITE);
    char byte;

    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++)
        CHECK(stream_write(stream, wrong[i], strlen(wrong[i]), NULL, 0) == ERROR_BAD_REQUEST);
    CHECK(stream_write(stream, "restart", 8, NULL, 0) == ERROR_BAD_REQUEST); /* with its zero */
    CHECK(stream_write(stream, "off", 4, NULL, 0) == ERROR_BAD_REQUEST);
    CHECK(stream_read(stream, &byte, 1, NULL, 0) == ERROR_NOT_SUPPORTED);
    CHECK(stream_close(stream) == OK);
    CHECK(open_error("/dev/power", OPEN_READ) == ERROR_NOT_SUPPORTED);
}

static void test_random(void)
{
    enum { MANY_BYTES = 100000 };
    Stream *stream = open_stream("/dev/random", OPEN_READ);
    unsigned char first[32], second[32], *many = mem_alloc(MANY_BYTES);
    unsigned counts[256] = { 0 }, missing = 0;
    size_t got = 5;

    CHECK(stream_read(stream, first, sizeof first, &got, 0) == OK && got == sizeof first);
    CHECK(stream_read(stream, second, sizeof second, &got, 0) == OK && got == sizeof second);
    CHECK(memcmp(first, second, sizeof first) != 0);
    CHECK(stream_read(stream, first, 0, &got, 0) == OK && got == 0);
    CHECK(stream_read(stream, first, 1, &got, 0) == OK && got == 1);
    CHECK(many && stream_read(stream, many, MANY_BYTES, &got, 0) == OK && got == MANY_BYTES);
    for (int i = 0; many && i < MANY_BYTES; i++)
        counts[many[i]]++;
    for (int i = 0; i < 256; i++)
        missing += counts[i] == 0;
    CHECK(missing == 0);
    mem_free(many);

    StreamWait wait = { .stream = stream, .wanted = WAIT_READ };
    CHECK(stream_wait(&wait, 1, 0) == OK && wait.ready);
    CHECK(stream_close(stream) == OK);
    CHECK(open_error("/dev/random", OPEN_WRITE) == ERROR_FILE_READ_ONLY);
}

static void test_null(void)
{
    enum { BIG = 50000 };
    Stream *stream = open_stream("/dev/null", OPEN_WRITE);
    char *big = mem_alloc(BIG); /* a static one would take flash, or the memory that the C6 needs */
    size_t count = 5;
    char byte;

    CHECK(big && stream_write(stream, big, BIG, &count, 0) == OK && count == BIG);
    CHECK(stream_write(stream, "", 0, &count, 0) == OK && count == 0);
    mem_free(big);
    CHECK(stream_read(stream, &byte, 1, &count, 0) == ERROR_STREAM_END && count == 0);
    StreamWait wait = { .stream = stream, .wanted = WAIT_WRITE };
    CHECK(stream_wait(&wait, 1, 0) == OK && wait.ready);
    CHECK(stream_close(stream) == OK);
}

static void test_paths(void)
{
    static const char *const paths[] = { "/dev/clock", "/dev/power", "/dev/random", "/dev/null" };
    char inside[32];

    for (int i = 0; i < 4; i++) {
        snprintf(inside, sizeof inside, "%s/x", paths[i]);
        CHECK(open_error(inside, OPEN_READ) == ERROR_FILE_NOT_FOUND);
        CHECK(open_error(inside, OPEN_WRITE | OPEN_CREATE) == ERROR_FILE_NOT_FOUND);
        CHECK(open_error(paths[i], OPEN_WRITE | OPEN_NEW) == ERROR_FILE_EXISTS);
    }
}

void kernel_main(void)
{
    static Driver *const drivers[] = { &chip.common, NULL };

    resolver_init();
    modules_init();
    drivers_start(drivers); /* it finds no chip */
    clock_db = open_db("/dev/clock", OPEN_WRITE);
    test_before_any_chip();
    test_listing();
    test_setting();
    test_refusals();
    test_subscribers();
    test_chip();
    test_file_date();
    test_power();
    test_random();
    test_null();
    test_paths();
    CHECK(db_close(clock_db) == OK);
    drivers_stop();
    test_end();
}
