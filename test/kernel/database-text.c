/* Databases of modules as text: read, edited and saved, as streams and as blocks. The modules are the test's
 * own. */
#include "database-values.h"

#include "block.h"
#include "log.h"
#include "ramdisk.h"
#include "stream.h"

#define STACK 16384

/* ---- /dev/fake: "values"; "plain", which keeps no comments; "clock", which changes by itself; "fixed",
 * read-only ---- */

static Values values = VALUES, plain = VALUES, clock_values = VALUES, fixed = VALUES;
static char last_update[256]; /* its changes, such as "a=1 -b ", for one thread */

static void describe(const DbChange *changes)
{
    size_t used = 0;

    for (const DbChange *c = changes; c->action && used < sizeof last_update; c++)
        used += (size_t)snprintf(last_update + used, sizeof last_update - used, "%s%s ",
                                 c->action == DB_SET       ? ""
                                 : c->action == DB_COMMENT ? "#"
                                                           : "-",
                                 c->key);
}

static Error update_and_tell(Resource *resource, const DbChange *changes)
{
    describe(changes);
    return update_values(resource, changes);
}

static Error open_fake(void *instance, const char *inside, unsigned how, Resource **resource)
{
    static const struct {
        const char *name;
        Values *values;
    } all[] = {
        { "values", &values }, { "plain", &plain }, { "clock", &clock_values }, { "fixed", &fixed },
    };

    (void)instance;
    (void)how;
    for (size_t i = 0; i < sizeof all / sizeof all[0]; i++)
        if (strcmp(inside, all[i].name) == 0) {
            *resource = &all[i].values->resource;
            return OK;
        }
    return ERROR_FILE_NOT_FOUND;
}

/* ---- Help ---- */

#define VALUES_PATH "/dev/fake/values"

static Stream *open_text(const char *path, unsigned how)
{
    Stream *stream = NULL;

    CHECK(stream_open(path, how, &stream, 0) == OK && stream);
    if (!stream)
        test_end();
    return stream;
}

static Block *open_block(const char *path, unsigned how)
{
    Block *block = NULL;

    CHECK(block_open(path, how, &block) == OK && block);
    if (!block)
        test_end();
    return block;
}

static bool is_text(const char *got, size_t size, const char *expected)
{
    bool same = size == strlen(expected) && memcmp(got, expected, size) == 0;

    if (!same) {
        test_print("found: ");
        for (size_t i = 0; i < size; i++)
            test_print((char[]){ got[i], '\0' });
        test_print("\n");
    }
    return same;
}

/* All of the text that this stream has. */
static bool reads(Stream *stream, const char *expected)
{
    char got[512];
    size_t size = 0;

    CHECK(stream_move(stream, 0, FROM_START, NULL) == OK);
    Error e = stream_read(stream, got, sizeof got, &size, 0);
    CHECK(e == (*expected ? OK : ERROR_STREAM_END));
    return is_text(got, size, expected);
}

/* The text of now. */
static bool text_of(const char *path, const char *expected)
{
    Stream *stream = open_text(path, OPEN_READ);
    bool same = reads(stream, expected);

    CHECK(stream_close(stream) == OK);
    return same;
}

static Error write_text(Stream *stream, const char *text)
{
    return stream_write(stream, text, strlen(text), NULL, 0);
}

/* All the text becomes this one. */
static void write_all(Block *block, const char *text)
{
    CHECK(block_resize(block, 0) == OK && block_write(block, 0, text, strlen(text), NULL) == OK);
}

static Error flush_at(Block *block, int expected_line)
{
    int line = 77;
    Error e = block_flush(block, &line);

    CHECK(line == expected_line);
    return e;
}

/* How many updates came since the last time. */
static int new_updates(void)
{
    static int before;
    int now = atomic_load(&updates), new = now - before;

    before = now;
    return new;
}

static bool updated(const char *changes)
{
    bool same = new_updates() == 1 && strcmp(last_update, changes) == 0;

    if (!same) {
        test_print("last update: ");
        test_print(last_update);
        test_print("\n");
    }
    return same;
}

/* ---- Reading ---- */

#define EVERYTHING \
    "{\"b\": true, \"i\": -5, \"d\": 2.0, \"s\": \"x\\\"y\", \"l\": [1, [2]], \"o\": {\"x\": 1, \"p\": {}}, " \
    "\"t\": [{\"n\": 1}, {\"n\": 2}]}"
#define EVERYTHING_TEXT \
    "b = true\ni = -5\nd = 2.0\ns = \"x\\\"y\"\nl = [1, [2]]\n\n[o]\nx = 1\n\n[o.p]\n\n[[t]]\nn = 1\n\n[[t]]\nn = 2\n"

static void test_reading(void)
{
    char got[256], byte;
    size_t size = 0, count;
    uint64_t length;

    fill(&values, EVERYTHING);
    CHECK(text_of(VALUES_PATH, EVERYTHING_TEXT));

    /* In pieces of 1 byte. */
    Stream *stream = open_text(VALUES_PATH, OPEN_READ);
    while (stream_read(stream, &byte, 1, &count, 0) == OK && size < sizeof got)
        got[size++] = byte;
    CHECK(is_text(got, size, EVERYTHING_TEXT));
    CHECK(stream_read(stream, &byte, 1, &count, 0) == ERROR_STREAM_END && count == 0);
    CHECK(stream_move(stream, -2, FROM_END, &length) == OK && length == strlen(EVERYTHING_TEXT) - 2);
    CHECK(stream_read(stream, got, sizeof got, &count, 0) == OK && is_text(got, count, "2\n"));
    StreamWait wait = { stream, WAIT_READ, false };
    CHECK(stream_wait(&wait, 1, 0) == OK && wait.ready);
    CHECK(stream_write(stream, "x", 1, &count, 0) == ERROR_FILE_READ_ONLY && count == 0);
    CHECK(stream_flush(stream, NULL) == OK && stream_close(stream) == OK);

    Block *block = open_block(VALUES_PATH, OPEN_READ);
    void *memory;
    CHECK(block_size(block, &length) == OK && length == strlen(EVERYTHING_TEXT));
    CHECK(block_read(block, 4, got, 4, &count) == OK && is_text(got, count, "true"));
    CHECK(block_read(block, length - 1, got, 4, &count) == OK && count == 1);
    CHECK(block_read(block, length + 9, got, 4, &count) == OK && count == 0);
    CHECK(block_write(block, 0, "x", 1, NULL) == ERROR_FILE_READ_ONLY);
    CHECK(block_resize(block, 0) == ERROR_FILE_READ_ONLY);
    CHECK(block_map(block, &memory) == ERROR_NOT_SUPPORTED && !memory);

    /* The text of the open, whatever changes. */
    fill(&values, "{\"a\": 1}");
    CHECK(block_read(block, 0, got, 4, &count) == OK && is_text(got, count, "b = "));
    CHECK(text_of(VALUES_PATH, "a = 1\n"));
    CHECK(block_close(block) == OK);
    fill(&values, "{}");
    CHECK(text_of(VALUES_PATH, ""));
    CHECK(new_updates() == 0);
}

static void test_opening(void)
{
    static const char *const no_text[] = { "[1]", "{\"a\": null}" }; /* TOML can't have them */
    Stream *stream = (Stream *)&values;
    Block *block = (Block *)&values;

    for (size_t i = 0; i < sizeof no_text / sizeof no_text[0]; i++) {
        fill(&values, no_text[i]);
        CHECK(stream_open(VALUES_PATH, OPEN_READ, &stream, 0) == ERROR_NOT_SUPPORTED && !stream);
    }
    fill(&values, "{\"a\": 1}");
    fill(&fixed, "{\"a\": 1}");
    CHECK(text_of("/dev/fake/fixed", "a = 1\n"));
    CHECK(stream_open("/dev/fake/fixed", OPEN_WRITE, &stream, 0) == ERROR_FILE_READ_ONLY && !stream);
    CHECK(block_open("/dev/fake/fixed", OPEN_WRITE | OPEN_EMPTY, &block) == ERROR_FILE_READ_ONLY && !block);
    CHECK(stream_open("/dev/fake", OPEN_READ, &stream, 0) != OK && !stream);
    CHECK(stream_open("/dev", OPEN_READ, &stream, 0) == ERROR_WRONG_TYPE && !stream);
    CHECK(block_open("/tmp", OPEN_READ, &block) == ERROR_WRONG_TYPE && !block);
    CHECK(block_open(VALUES_PATH, OPEN_WRITE | OPEN_END, &block) == ERROR_BAD_REQUEST);
    CHECK(stream_open(VALUES_PATH, OPEN_EMPTY, &stream, 0) == ERROR_BAD_REQUEST);
    CHECK(stream_close(open_text(VALUES_PATH, OPEN_WRITE | OPEN_CREATE)) == OK); /* it is there */
    CHECK(new_updates() == 0);
}

/* ---- Saving ---- */

static void test_one_key(void)
{
    fill(&values, "{\"a\": 1, \"b\": 2, \"o\": {\"x\": 3}}");
    Block *block = open_block(VALUES_PATH, OPEN_WRITE);

    CHECK(block_write(block, 4, "7", 1, NULL) == OK);
    CHECK(has(&values, "{\"a\": 1, \"b\": 2, \"o\": {\"x\": 3}}") && new_updates() == 0);
    CHECK(text_of(VALUES_PATH, "a = 1\nb = 2\n\n[o]\nx = 3\n")); /* nobody else sees it */
    CHECK(flush_at(block, 0) == OK && updated("a "));
    CHECK(has(&values, "{\"a\": 7, \"b\": 2, \"o\": {\"x\": 3}}"));
    CHECK(flush_at(block, 0) == OK && new_updates() == 0);

    /* A second save compares with the first one. */
    write_all(block, "b = 2\n\n[o]\nx = 4\ny = \"new\"\n");
    CHECK(block_close(block) == OK && updated("-a o/x o/y "));
    CHECK(has(&values, "{\"b\": 2, \"o\": {\"x\": 4, \"y\": \"new\"}}"));

    /* As a stream, at the end. */
    Stream *stream = open_text(VALUES_PATH, OPEN_WRITE | OPEN_END);
    CHECK(write_text(stream, "z = 1\n") == OK);
    CHECK(stream_close(stream) == OK && updated("o/z "));

    /* All of it again, from an empty one. */
    stream = open_text(VALUES_PATH, OPEN_WRITE | OPEN_EMPTY);
    CHECK(reads(stream, ""));
    CHECK(write_text(stream, "b = 3\no = {z = 1, y = \"new\", x = 4}\n") == OK);
    CHECK(stream_close(stream) == OK && updated("b "));
    CHECK(has(&values, "{\"b\": 3, \"o\": {\"x\": 4, \"y\": \"new\", \"z\": 1}}"));
}

static void test_nothing_to_save(void)
{
    fill(&values, "{\"a\": 1, \"b\": 2}");
    CHECK(block_close(open_block(VALUES_PATH, OPEN_WRITE)) == OK);
    Block *block = open_block(VALUES_PATH, OPEN_WRITE);
    CHECK(block_write(block, 0, "a", 1, NULL) == OK && block_flush(block, NULL) == OK);
    write_all(block, "b   =   2\n\n\na = 1\n"); /* the spaces and the order are no change */
    CHECK(block_close(block) == OK && new_updates() == 0);

    block = open_block(VALUES_PATH, OPEN_WRITE);
    write_all(block, "a = 5\n");
    CHECK(block_abandon(block) == OK);
    Stream *stream = open_text(VALUES_PATH, OPEN_WRITE | OPEN_EMPTY);
    CHECK(stream_abandon(stream) == OK && new_updates() == 0);
    CHECK(has(&values, "{\"a\": 1, \"b\": 2}"));

    /* An empty text is an empty database. */
    CHECK(stream_close(open_text(VALUES_PATH, OPEN_WRITE | OPEN_EMPTY)) == OK && updated("-b -a "));
    CHECK(has(&values, "{}"));
}

/* A value that changed by itself isn't put back. */
static void test_by_itself(void)
{
    static const DbChange tick[] = {
        { .action = DB_SET, .key = "time", .value = { .type = DB_INT, .integer = 200 } }, { 0 },
    };

    fill(&clock_values, "{\"time\": 100, \"zone\": \"UTC\"}");
    Stream *stream = open_text("/dev/fake/clock", OPEN_WRITE | OPEN_EMPTY);
    Block *block = open_block("/dev/fake/clock", OPEN_WRITE);
    CHECK(db_memory_update(clock_values.db, tick) == OK);
    CHECK(write_text(stream, "time = 100\nzone = \"BRT\"\n") == OK);
    CHECK(stream_close(stream) == OK && updated("zone "));
    CHECK(has(&clock_values, "{\"time\": 200, \"zone\": \"BRT\"}"));
    write_all(block, "time = 100\nzone = \"CET\"\n");
    CHECK(block_close(block) == OK && updated("zone "));
    CHECK(has(&clock_values, "{\"time\": 200, \"zone\": \"CET\"}"));
}

static void test_two_drafts(void)
{
    fill(&values, "{\"a\": 1, \"b\": 1, \"c\": 1}");
    Block *one = open_block(VALUES_PATH, OPEN_WRITE), *two = open_block(VALUES_PATH, OPEN_WRITE);

    write_all(one, "a = 2\nb = 1\nc = 2\n");
    write_all(two, "a = 1\nb = 3\nc = 3\n");
    CHECK(block_flush(one, NULL) == OK && updated("a c "));
    CHECK(block_flush(two, NULL) == OK && updated("b c "));
    CHECK(has(&values, "{\"a\": 2, \"b\": 3, \"c\": 3}"));
    write_all(one, "a = 4\nb = 1\nc = 2\n");
    CHECK(block_close(one) == OK && updated("a ") && block_close(two) == OK && new_updates() == 0);
    CHECK(has(&values, "{\"a\": 4, \"b\": 3, \"c\": 3}"));

    /* What it would change is gone: nothing changes, and it can be corrected. */
    one = open_block(VALUES_PATH, OPEN_WRITE);
    Database *db = open_db(VALUES_PATH, OPEN_WRITE);
    CHECK(db_remove(db, "a") == OK && db_close(db) == OK && updated("-a "));
    write_all(one, "b = 9\nc = 3\n");
    CHECK(flush_at(one, 0) == ERROR_NOT_FOUND && new_updates() == 1);
    CHECK(has(&values, "{\"b\": 3, \"c\": 3}"));
    write_all(one, "a = 4\nb = 9\nc = 3\n");
    CHECK(block_close(one) == OK && updated("b ") && has(&values, "{\"b\": 9, \"c\": 3}"));
}

static void test_refused(void)
{
    int line = 77;

    fill(&values, "{\"a\": 1, \"b\": 2}");
    Block *block = open_block(VALUES_PATH, OPEN_WRITE);
    write_all(block, "a = 1\nb = = 2\n");
    CHECK(flush_at(block, 2) == ERROR_BAD_TEXT && flush_at(block, 2) == ERROR_BAD_TEXT);
    CHECK(new_updates() == 0);
    write_all(block, "a = 1\nb = 3\n");
    values.refuse = ERROR_NO_ANSWER;
    CHECK(flush_at(block, 0) == ERROR_NO_ANSWER && updated("b "));
    CHECK(has(&values, "{\"a\": 1, \"b\": 2}"));
    values.refuse = OK;
    CHECK(flush_at(block, 0) == OK && updated("b ") && has(&values, "{\"a\": 1, \"b\": 3}"));
    write_all(block, "a = inf\nb = 3\n"); /* as db_set_decimal */
    CHECK(flush_at(block, 0) == ERROR_BAD_REQUEST && new_updates() == 0);
    write_all(block, "a\n");
    CHECK(block_close(block) == ERROR_BAD_TEXT && new_updates() == 0);

    Stream *stream = open_text(VALUES_PATH, OPEN_WRITE | OPEN_EMPTY);
    CHECK(write_text(stream, "a = 1\n\nb") == OK);
    CHECK(stream_flush(stream, &line) == ERROR_BAD_TEXT && line == 3);
    CHECK(stream_move(stream, 0, FROM_START, NULL) == OK);
    CHECK(write_text(stream, "a = 5\n#") == OK && stream_flush(stream, &line) == OK && line == 0);
    CHECK(updated("# -b a ")); /* the text is now "a = 5" and the comment "b" */
    values.refuse = ERROR_NO_ANSWER;
    CHECK(write_text(stream, "\nc = 1") == OK && stream_close(stream) == ERROR_NO_ANSWER);
    values.refuse = OK;
    CHECK(has(&values, "{\"a\": 5}") && new_updates() == 1);
}

static void test_comments(void)
{
    plain.resource.get_comment = NULL;
    fill(&values, "{\"a\": 1, \"b\": 2}");
    fill(&plain, "{\"a\": 1, \"b\": 2}");
    Block *with = open_block(VALUES_PATH, OPEN_WRITE), *without = open_block("/dev/fake/plain", OPEN_WRITE);

    write_all(with, "# one\na = 1\nb = 2\n");
    CHECK(block_close(with) == OK && updated("#a "));
    CHECK(text_of(VALUES_PATH, "# one\na = 1\nb = 2\n"));
    write_all(without, "# one\na = 1\nb = 2\n");
    CHECK(block_flush(without, NULL) == OK && new_updates() == 0);
    write_all(without, "# one\na = 1\nb = 3\n");
    CHECK(block_close(without) == OK && updated("b "));
    CHECK(text_of("/dev/fake/plain", "a = 1\nb = 3\n"));
}

static void test_subscribers(void)
{
    fill(&values, "{\"a\": 1, \"b\": 2}");
    Database *db = open_db(VALUES_PATH, OPEN_READ);
    Stream *a, *b;
    CHECK(db_subscribe(db, "a", &a) == OK && db_subscribe(db, "b", &b) == OK);
    Block *block = open_block(VALUES_PATH, OPEN_WRITE);

    write_all(block, "a = 1\nb = 3\n");
    CHECK(stream_read(b, NULL, 0, NULL, 0) == ERROR_TIME_LIMIT);
    CHECK(block_flush(block, NULL) == OK && int_of(db, "b") == 3);
    CHECK(stream_read(b, NULL, 0, NULL, 0) == OK && stream_read(a, NULL, 0, NULL, 0) == ERROR_TIME_LIMIT);
    write_all(block, "a = 1\nb = 4\n");
    values.refuse = ERROR_NO_ANSWER;
    CHECK(block_close(block) == ERROR_NO_ANSWER && stream_read(b, NULL, 0, NULL, 0) == ERROR_TIME_LIMIT);
    values.refuse = OK;
    CHECK(stream_close(a) == OK && stream_close(b) == OK && db_close(db) == OK);
    new_updates();
}

/* ---- Limits ---- */

static void test_limits(void)
{
    static char piece[4096];
    size_t count = 7;
    uint64_t size;

    memset(piece, '\n', sizeof piece);
    fill(&values, "{\"a\": 1}");
    Block *block = open_block(VALUES_PATH, OPEN_WRITE);
    CHECK(block_resize(block, DB_TEXT_MAX + 1) == ERROR_FILE_TOO_BIG);
    CHECK(block_write(block, DB_TEXT_MAX, "x", 1, &count) == ERROR_FILE_TOO_BIG && count == 0);
    CHECK(block_write(block, AT_END - 1, "x", 1, &count) == ERROR_FILE_TOO_BIG && count == 0);
    CHECK(block_size(block, &size) == OK && size == 6);
    for (int i = 0; i < DB_TEXT_MAX / (int)sizeof piece - 1; i++)
        if (block_write(block, AT_END, piece, sizeof piece, NULL) != OK)
            CHECK(!"written");
    CHECK(block_write(block, AT_END, piece, sizeof piece, &count) == ERROR_FILE_TOO_BIG && count == 0);
    CHECK(block_write(block, AT_END, piece, sizeof piece - 6, &count) == OK);
    CHECK(block_size(block, &size) == OK && size == DB_TEXT_MAX);
    CHECK(block_write(block, 4, "2", 1, NULL) == OK);
    CHECK(block_close(block) == OK && updated("a ") && has(&values, "{\"a\": 2}"));

    /* The gap is zeros, which TOML can't have. */
    block = open_block(VALUES_PATH, OPEN_WRITE);
    CHECK(block_write(block, 8, "#", 1, NULL) == OK && block_size(block, &size) == OK && size == 9);
    CHECK(block_read(block, 5, piece, 4, NULL) == OK && memcmp(piece, "\n\0\0#", 4) == 0);
    CHECK(flush_at(block, 2) == ERROR_BAD_TEXT && block_abandon(block) == OK);
}

static Place *test_device_gone(Place *place)
{
    char got[8];
    size_t count;
    uint64_t size;
    int line = 77;

    fill(&values, "{\"a\": 1}");
    Block *written = open_block(VALUES_PATH, OPEN_WRITE), *unchanged = open_block(VALUES_PATH, OPEN_WRITE);
    Block *abandoned = open_block(VALUES_PATH, OPEN_WRITE);
    Stream *stream = open_text(VALUES_PATH, OPEN_READ);
    write_all(written, "a = = 2\n");
    write_all(abandoned, "a = 3\n");
    resolver_remove(place);
    CHECK(block_read(written, 0, got, 1, &count) == ERROR_GONE && count == 0);
    CHECK(block_write(written, 0, "a", 1, NULL) == ERROR_GONE && block_resize(written, 0) == ERROR_GONE);
    CHECK(block_size(written, &size) == ERROR_GONE);
    CHECK(block_flush(written, &line) == ERROR_GONE && line == 0);
    CHECK(block_flush(unchanged, NULL) == ERROR_GONE);
    CHECK(stream_read(stream, got, 1, NULL, 0) == ERROR_GONE);
    place = resolver_add("fake", open_fake, NULL);
    CHECK(block_close(written) == ERROR_GONE && block_close(unchanged) == OK);
    CHECK(block_abandon(abandoned) == OK && stream_close(stream) == OK);
    CHECK(new_updates() == 0 && has(&values, "{\"a\": 1}"));
    return place;
}

/* ---- Leaks and threads ---- */

static void test_leaks(void)
{
    size_t before = 0;

    fill(&values, "{\"a\": 1, \"l\": [1, {\"b\": \"text\"}]}");
    for (int i = 0; i <= 100; i++) {
        Block *block = open_block(VALUES_PATH, OPEN_WRITE | (i % 3 ? 0 : OPEN_EMPTY)), *none;

        write_all(block, i % 2 ? "a = 2\nl = [1, {b = \"text\"}]\n" : "a = 1\nl = [1, {b = \"other\"}]\n");
        CHECK(block_flush(block, NULL) == OK);
        write_all(block, "a = = 1\n");
        CHECK((i % 4 ? block_close(block) : block_abandon(block)) == (i % 4 ? ERROR_BAD_TEXT : OK));
        CHECK(text_of(VALUES_PATH, i % 2 ? "a = 2\nl = [1, { b = \"text\" }]\n"
                                         : "a = 1\nl = [1, { b = \"other\" }]\n"));
        CHECK(block_open("/dev/fake/fixed", OPEN_WRITE, &none) == ERROR_FILE_READ_ONLY);
        if (i == 0) /* the first may leave something for the next ones */
            before = mem_free_size();
    }
    CHECK(mem_free_size() + 1024 > before);
    new_updates();
}

#define THREADS 4
#define ROUNDS 100

static atomic_int ended;

/* A key of its own, which nobody else changes. */
static void edit_key(void *arg)
{
    const char *key = arg;
    char got[128], line[16];
    size_t size;

    for (int i = 1; i <= ROUNDS; i++) {
        Block *block = open_block(VALUES_PATH, OPEN_WRITE);

        CHECK(block_read(block, 0, got, sizeof got - 1, &size) == OK);
        got[size] = '\0';
        snprintf(line, sizeof line, "%s = %d\n", key, 1000 + i - 1);
        char *place = strstr(got, line);
        CHECK(place);
        if (place) {
            snprintf(line, sizeof line, "%d", 1000 + i);
            CHECK(block_write(block, (uint64_t)(place - got) + 4, line, 4, NULL) == OK);
        }
        CHECK(block_close(block) == OK);
    }
    atomic_fetch_add(&ended, 1);
}

static void test_threads(void)
{
    static char keys[THREADS][2] = { "a", "b", "c", "d" };

    fill(&values, "{\"a\": 1000, \"b\": 1000, \"c\": 1000, \"d\": 1000}");
    values.resource.update = update_values; /* last_update is for one thread */
    for (int i = 0; i < THREADS; i++)
        CHECK(thread_create("edit", edit_key, keys[i], STACK, PRIORITY_NORMAL));
    WAIT_SOON(atomic_load(&ended) == THREADS);
    CHECK(atomic_load(&ended) == THREADS);
    if (atomic_load(&ended) != THREADS)
        test_end();
    CHECK(has(&values, "{\"a\": 1100, \"b\": 1100, \"c\": 1100, \"d\": 1100}"));
}

/* For the log only. */
static void measure(void)
{
    static char text[2048];
    size_t size = 0;

    for (int i = 0; size < sizeof text - 32; i++)
        size += (size_t)snprintf(text + size, sizeof text - size, "setting%d = %d\n", i, i);
    fill(&values, "{}");
    Block *block = open_block(VALUES_PATH, OPEN_WRITE);
    write_all(block, text);
    CHECK(block_close(block) == OK);
    uint64_t start = time_now_us();
    block = open_block(VALUES_PATH, OPEN_WRITE);
    uint64_t opened = time_now_us();
    CHECK(block_write(block, 11, "5", 1, NULL) == OK && block_close(block) == OK);
    log_info("test", "2 KB of settings: opened in %u us, one changed and saved in %u us",
             (unsigned)(opened - start), (unsigned)(time_now_us() - opened));
}

void kernel_main(void)
{
    resolver_init();
    ramdisk_init();
    values.resource.update = plain.resource.update = clock_values.resource.update = update_and_tell;
    fixed.resource.update = NULL;
    Place *place = resolver_add("fake", open_fake, NULL);
    test_reading();
    test_opening();
    test_one_key();
    test_nothing_to_save();
    test_by_itself();
    test_two_drafts();
    test_refused();
    test_comments();
    test_subscribers();
    test_limits();
    place = test_device_gone(place);
    test_leaks();
    test_threads();
    measure();
    resolver_remove(place);
    test_end();
}
