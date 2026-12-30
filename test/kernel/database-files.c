/* TOML and JSON files as databases: in /tmp, in a card in memory, and in /rom. */
#include "database-values.h"

#include <math.h>
#include <stdlib.h>

#include "stream.h"

#include "card-files.h"
#include "log.h"
#include "memory-cards.h"
#include "ramdisk.h"
#include "rom.h"

#define STACK 16384
#define MB (1024 * 1024)

static const char *folder; /* where the files of a test are: "/tmp" or "/sd" */

/* ---- Help ---- */

/* The last four are good. */
static const char *path_of(const char *name)
{
    static char paths[4][64];
    static unsigned next;
    char *path = paths[next++ % 4];

    snprintf(path, sizeof paths[0], "%s/%s", folder, name);
    return path;
}

static Database *open_file(const char *name, unsigned how)
{
    return open_db(path_of(name), how);
}

static void put_file(const char *name, const char *text)
{
    Stream *stream;

    CHECK(stream_open(path_of(name), OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &stream, 0) == OK);
    if (!stream)
        test_end();
    CHECK(stream_write(stream, text, strlen(text), NULL, 0) == OK && stream_close(stream) == OK);
}

/* Is this all of the file? */
static bool file_is(const char *name, const char *text)
{
    static char got[512];
    Stream *stream;
    size_t size = 0;

    if (stream_open(path_of(name), OPEN_READ, &stream, 0) != OK)
        return false;
    Error e = stream_read(stream, got, sizeof got - 1, &size, 0);
    CHECK(e == OK || e == ERROR_STREAM_END);
    CHECK(stream_close(stream) == OK);
    got[size] = '\0';
    bool same = strcmp(got, text) == 0;
    if (!same) {
        test_print("found: ");
        test_print(got);
        test_print("\n");
    }
    return same;
}

/* new_name NULL: removes it. */
static void change_name(const char *name, const char *new_name)
{
    Database *db = open_db(folder, OPEN_WRITE);

    CHECK((new_name ? db_move(db, name, db, new_name, true) : db_remove(db, name)) == OK);
    CHECK(db_close(db) == OK);
}

static void remove_file(const char *name)
{
    change_name(name, NULL);
}

static bool exists(const char *name)
{
    Stream *stream;
    Error e = stream_open(path_of(name), OPEN_READ, &stream, 0);

    if (e == OK)
        stream_close(stream);
    return e == OK;
}

static Error open_error(const char *name, unsigned how, int *line)
{
    Database *db = NULL;
    Error e = db_open(path_of(name), how, &db, line, 0);

    CHECK((e == OK) == (db != NULL));
    if (db)
        db_abandon(db);
    return e;
}

/* ---- One file ---- */

static void test_toml(void)
{
    static const char before[] = "# The size\nwidth = 640 # in pixels\n\n[ player ]\nname = 'Ana'\n# last\n";
    Database *db;

    put_file("a.toml", before);
    db = open_file("a.toml", OPEN_WRITE);
    CHECK(int_of(db, "width") == 640 && text_is(db, "player/name", "Ana"));
    CHECK(comment_is(db, "width", "The size\nin pixels") && comment_is(db, "", "last"));
    CHECK(db_set_int(db, "width", 800) == OK && db_set_int(db, "height", 600) == OK);
    CHECK(db_set_comment(db, "player/name", "Who plays") == OK);
    CHECK(db_set_decimal(db, "far", INFINITY) == OK && db_set_null(db, "none") == ERROR_NOT_SUPPORTED);
    CHECK(file_is("a.toml", before)); /* not before the flush */
    CHECK(db_close(db) == OK);
    CHECK(file_is("a.toml", "# The size\n# in pixels\nwidth = 800\nheight = 600\nfar = inf\n\n"
                            "[player]\n# Who plays\nname = \"Ana\"\n# last\n"));
    remove_file("a.toml");
}

static void test_json(void)
{
    static const char before[] = "{\"a\": null, \"list\": [1, 2.0]}";
    Database *db;

    put_file("a.JSON", before);
    db = open_file("a.JSON", OPEN_WRITE);
    CHECK(type_is(db, "a", DB_NULL) && type_is(db, "list/1", DB_DECIMAL));
    CHECK(db_set_null(db, "b") == OK && db_set_bool(db, "list/-", true) == OK);
    CHECK(db_set_comment(db, "a", "x") == ERROR_NOT_SUPPORTED && comment_is(db, "a", ""));
    CHECK(db_get_comment(db, "c", NULL, 0, NULL) == ERROR_NOT_FOUND);
    CHECK(db_set_decimal(db, "c", INFINITY) == ERROR_BAD_REQUEST);
    CHECK(db_set_decimal(db, "c", NAN) == ERROR_BAD_REQUEST);
    CHECK(db_flush(db) == OK && db_close(db) == OK);
    CHECK(file_is("a.JSON", "{\n  \"a\": null,\n  \"list\": [\n    1,\n    2.0,\n    true\n  ],\n"
                            "  \"b\": null\n}\n"));
    remove_file("a.JSON");
}

static void test_new(void)
{
    Database *db;

    CHECK(open_error("new", OPEN_WRITE, NULL) == ERROR_FILE_NOT_FOUND);
    CHECK(open_error("new", OPEN_WRITE | OPEN_CREATE | OPEN_END, NULL) == ERROR_BAD_REQUEST);
    CHECK(open_error("new", OPEN_EMPTY, NULL) == ERROR_BAD_REQUEST && !exists("new"));
    db = open_file("new", OPEN_WRITE | OPEN_NEW);
    CHECK(type_is(db, "", DB_OBJECT) && file_is("new", ""));
    CHECK(open_error("new", OPEN_WRITE | OPEN_NEW, NULL) == ERROR_FILE_EXISTS);
    CHECK(db_flush(db) == OK && file_is("new", ""));
    CHECK(db_set_int(db, "a", 1) == OK && db_close(db) == OK && file_is("new", "a = 1\n"));

    db = open_file("new", OPEN_WRITE | OPEN_CREATE);
    CHECK(int_of(db, "a") == 1 && db_set_int(db, "a", 2) == OK);
    db_abandon(db); /* a crash saves nothing */
    db = open_file("new", OPEN_READ);
    CHECK(int_of(db, "a") == 1 && db_set_int(db, "a", 2) == ERROR_FILE_READ_ONLY);
    CHECK(db_close(db) == OK && file_is("new", "a = 1\n"));
    remove_file("new");
}

/* What nobody changed isn't written. */
static void test_date(void)
{
    char before[64], after[64];
    Database *files = open_db(folder, OPEN_READ), *db;

    put_file("date", "a  =  1");
    CHECK(db_get_text(files, "date/date", before, sizeof before, NULL) == OK);
    thread_sleep(5);
    db = open_file("date", OPEN_WRITE);
    CHECK(db_set_int(db, "a", 2) == OK);
    db_undo(db);
    CHECK(db_flush(db) == OK && int_of(db, "a") == 1 && db_close(db) == OK);
    CHECK(db_get_text(files, "date/date", after, sizeof after, NULL) == OK);
    CHECK(strcmp(before, after) == 0 && file_is("date", "a  =  1"));
    CHECK(db_close(files) == OK);
    remove_file("date");
}

static void test_bad(void)
{
    Database *db, *other;
    int line = 9;

    put_file("bad", "a = 1\nb = \nc = 3\n");
    CHECK(open_error("bad", OPEN_READ, &line) == ERROR_BAD_TEXT && line == 2);
    CHECK(open_error("bad", OPEN_WRITE, NULL) == ERROR_BAD_TEXT);

    /* It can be replaced, and until the flush the old text is there, also for others. */
    db = open_file("bad", OPEN_WRITE | OPEN_EMPTY);
    CHECK(type_error(db, "a") == ERROR_NOT_FOUND && type_is(db, "", DB_OBJECT));
    CHECK(open_error("bad", OPEN_READ, &line) == ERROR_BAD_TEXT && line == 2);
    CHECK(db_set_int(db, "d", 4) == OK && file_is("bad", "a = 1\nb = \nc = 3\n"));
    CHECK(db_flush(db) == OK && file_is("bad", "d = 4\n"));
    other = open_file("bad", OPEN_READ);
    CHECK(int_of(other, "d") == 4 && db_close(other) == OK);
    CHECK(db_set_int(db, "e", 5) == OK && db_close(db) == OK && file_is("bad", "d = 4\ne = 5\n"));

    /* Undone, it isn't emptied either. */
    put_file("bad", "a = \n");
    db = open_file("bad", OPEN_WRITE | OPEN_EMPTY);
    db_undo(db);
    CHECK(type_error(db, "a") == ERROR_BAD_TEXT && db_set_int(db, "a", 1) == ERROR_BAD_TEXT);
    CHECK(db_close(db) == OK && file_is("bad", "a = \n"));
    remove_file("bad");
}

static void test_emptying(void)
{
    Database *db, *other;

    put_file("full", "# A\na = 1\nb = 2\n# end\n");
    CHECK(db_close(open_file("full", OPEN_WRITE | OPEN_EMPTY)) == OK && file_is("full", ""));
    put_file("full", " ");
    CHECK(db_close(open_file("full", OPEN_WRITE | OPEN_EMPTY)) == OK && file_is("full", ""));

    /* Others have it open, from before and from after. */
    put_file("full", "# A\na = 1\nb = 2\n# end\n");
    other = open_file("full", OPEN_WRITE);
    db = open_file("full", OPEN_WRITE | OPEN_EMPTY);
    CHECK(type_error(db, "b") == ERROR_NOT_FOUND && comment_is(db, "", ""));
    CHECK(db_set_int(db, "a", 3) == OK && int_of(other, "a") == 1 && comment_is(other, "", "end"));
    CHECK(db_flush(db) == OK && int_of(other, "a") == 3 && file_is("full", "a = 3\n"));
    CHECK(type_error(other, "b") == ERROR_NOT_FOUND && comment_is(other, "a", ""));
    CHECK(db_close(db) == OK && db_close(other) == OK);
    db = open_file("full", OPEN_WRITE | OPEN_EMPTY);
    other = open_file("full", OPEN_READ);
    CHECK(int_of(other, "a") == 3 && db_set_int(db, "c", 1) == OK && db_close(db) == OK);
    CHECK(int_of(other, "c") == 1 && type_error(other, "a") == ERROR_NOT_FOUND);
    CHECK(db_close(other) == OK && file_is("full", "c = 1\n"));

    /* A crash: the old values stay. */
    db = open_file("full", OPEN_WRITE | OPEN_EMPTY);
    db_abandon(db);
    CHECK(file_is("full", "c = 1\n"));
    remove_file("full");
}

/* ---- Sharing and names ---- */

static void test_shared(void)
{
    Database *files = open_db(folder, OPEN_WRITE), *one, *link, *third;

    put_file("shared", "a = 1\nb = 1\n");
    CHECK(db_set_empty(files, "link", DB_OBJECT) == OK && db_set_text(files, "link/type", "link") == OK);
    CHECK(db_set_text(files, "link/to", "shared") == OK && db_close(files) == OK);
    one = open_file("shared", OPEN_READ);
    link = open_file("link", OPEN_WRITE); /* the first one could only read */
    third = open_file(strcmp(folder, "/sd") == 0 ? "SHARED" : "./shared", OPEN_WRITE);
    CHECK(db_set_int(link, "a", 2) == OK && int_of(one, "a") == 1 && int_of(third, "a") == 1);
    CHECK(db_flush(link) == OK && int_of(one, "a") == 2 && int_of(third, "a") == 2);
    CHECK(db_set_int(third, "b", 3) == OK && db_set_int(link, "a", 4) == OK);
    CHECK(db_close(link) == OK && db_close(third) == OK);
    CHECK(int_of(one, "a") == 4 && int_of(one, "b") == 3 && file_is("shared", "a = 4\nb = 3\n"));

    /* What goes through the values holds the file. */
    Keys *keys;
    char name[8];
    DbValue value = { 0 };
    CHECK(db_keys_start(one, "", &keys) == OK && db_close(one) == OK);
    CHECK(db_keys_next(keys, name, sizeof name, &value) == OK && value.integer == 4);
    CHECK(db_keys_next(keys, name, sizeof name, &value) == OK && value.integer == 3);
    CHECK(db_keys_next(keys, name, sizeof name, &value) == ERROR_KEYS_END);
    db_keys_end(keys);
    remove_file("link");
    remove_file("shared");
}

static void test_names(void)
{
    Database *db, *files;

    put_file("name", "# A\na = 1\n");
    db = open_file("name", OPEN_WRITE);
    change_name("name", "name.json");
    CHECK(comment_is(db, "a", "") && db_set_comment(db, "a", "x") == ERROR_NOT_SUPPORTED);
    CHECK(db_set_null(db, "b") == OK && db_flush(db) == OK);
    CHECK(!exists("name") && file_is("name.json", "{\n  \"a\": 1,\n  \"b\": null\n}\n"));

    /* A null can't come along. */
    change_name("name.json", "again");
    CHECK(comment_is(db, "a", "A") && db_set_null(db, "c") == ERROR_NOT_SUPPORTED);
    CHECK(db_set_int(db, "a", 2) == OK && db_flush(db) == ERROR_NOT_SUPPORTED);
    CHECK(file_is("again", "{\n  \"a\": 1,\n  \"b\": null\n}\n"));
    CHECK(db_remove(db, "b") == OK && db_flush(db) == OK && file_is("again", "# A\na = 2\n"));

    /* A folder above it. */
    files = open_db(folder, OPEN_WRITE);
    CHECK(db_set_empty(files, "inside", DB_OBJECT) == OK);
    CHECK(db_set_text(files, "inside/type", "folder") == OK && db_flush(files) == OK);
    Database *inside = open_file("inside", OPEN_WRITE);
    CHECK(db_move(files, "again", inside, "deep", false) == OK && db_flush(files) == OK);
    CHECK(db_close(inside) == OK && db_move(files, "inside", files, "other", false) == OK);
    CHECK(db_close(files) == OK && db_set_int(db, "a", 3) == OK && db_flush(db) == OK);
    CHECK(file_is("other/deep", "# A\na = 3\n") && !exists("again") && !exists("inside/deep"));

    /* Removed, a save doesn't bring it back. */
    files = open_file("other", OPEN_WRITE);
    CHECK(db_remove(files, "deep") == OK && db_close(files) == OK);
    CHECK(db_set_int(db, "a", 4) == OK && db_flush(db) == OK && int_of(db, "a") == 4);
    CHECK(!exists("other/deep") && db_close(db) == OK && !exists("other/deep"));
    remove_file("other");
}

/* A root that TOML can't have. */
static void test_other_roots(void)
{
    Database *db;

    put_file("root.json", "[1, 2]");
    db = open_file("root.json", OPEN_WRITE);
    CHECK(db_set_int(db, "-", 3) == OK && db_flush(db) == OK);
    CHECK(file_is("root.json", "[\n  1,\n  2,\n  3\n]\n"));
    change_name("root.json", "root");
    CHECK(db_set_int(db, "0", 4) == OK && db_flush(db) == ERROR_NOT_SUPPORTED);
    CHECK(db_close(db) == ERROR_NOT_SUPPORTED && file_is("root", "[\n  1,\n  2,\n  3\n]\n"));
    remove_file("root");
}

static void test_moves(void)
{
    Database *from, *to;

    put_file("from", "# A\na = 1\nb = [1, { x = 2 }]\nc = 1\n");
    put_file("to.json", "");
    from = open_file("from", OPEN_WRITE);
    to = open_file("to.json", OPEN_WRITE);
    CHECK(db_move(from, "a", to, "a", false) == OK && db_move(from, "b", to, "b", false) == OK);
    CHECK(db_close(to) == OK); /* it isn't needed any more */
    CHECK(file_is("to.json", "") && db_close(from) == OK && file_is("from", "c = 1\n"));
    CHECK(file_is("to.json", "{\n  \"a\": 1,\n  \"b\": [\n    1,\n    {\n      \"x\": 2\n    }\n  ]\n}\n"));

    /* A null doesn't fit in the other one: nothing happens. */
    put_file("to.json", "{\"n\": null}");
    from = open_file("to.json", OPEN_WRITE);
    to = open_file("from", OPEN_WRITE);
    CHECK(db_move(from, "n", to, "n", false) == OK && db_flush(from) == ERROR_NOT_SUPPORTED);
    db_undo(from);
    CHECK(type_is(from, "n", DB_NULL) && db_close(from) == OK && db_close(to) == OK);
    CHECK(file_is("from", "c = 1\n") && file_is("to.json", "{\"n\": null}"));

    /* The second save fails, since the file became a TOML one and has a null: it is in both. */
    put_file("two.json", "{\"m\": 1, \"n\": null}");
    from = open_file("two.json", OPEN_WRITE);
    to = open_file("from", OPEN_WRITE);
    change_name("two.json", "two");
    CHECK(db_move(from, "m", to, "m", false) == OK && db_flush(from) == ERROR_NOT_SUPPORTED);
    CHECK(file_is("from", "c = 1\nm = 1\n") && file_is("two", "{\"m\": 1, \"n\": null}"));
    CHECK(int_of(to, "m") == 1 && db_remove(from, "n") == OK && db_flush(from) == OK);
    CHECK(file_is("two", "") && file_is("from", "c = 1\nm = 1\n"));
    CHECK(db_close(from) == OK && db_close(to) == OK);
    remove_file("from");
    remove_file("two");
    remove_file("to.json");
}

/* ---- Several threads ---- */

#define THREADS 4
#define ROUNDS 20

static atomic_int ended;
static char path_for_threads[64];

static void set_own_key(void *arg)
{
    char key[2] = { *(const char *)arg, '\0' };
    Database *db;

    for (int i = 1; i <= ROUNDS; i++) { /* opened each time: the file is also read and freed */
        CHECK(db_open(path_for_threads, OPEN_WRITE, &db, NULL, 0) == OK);
        if (!db)
            break;
        CHECK((i == 1 || int_of(db, key) == i - 1) && db_set_int(db, key, i) == OK);
        CHECK(db_close(db) == OK);
    }
    atomic_fetch_add(&ended, 1);
}

static void test_threads(void)
{
    static char keys[] = "abcd";
    char key[2] = "";

    put_file("threads", "");
    strcpy(path_for_threads, path_of("threads"));
    atomic_store(&ended, 0);
    for (int i = 0; i < THREADS; i++)
        CHECK(thread_create("set", set_own_key, &keys[i], STACK, PRIORITY_NORMAL));
    WAIT_SOON(atomic_load(&ended) == THREADS);
    CHECK(atomic_load(&ended) == THREADS);
    if (atomic_load(&ended) != THREADS)
        test_end();
    Database *db = open_file("threads", OPEN_READ);
    for (int i = 0; i < THREADS; i++) {
        key[0] = keys[i];
        CHECK(int_of(db, key) == ROUNDS);
    }
    CHECK(db_close(db) == OK);
    remove_file("threads");
}

/* ---- Limits ---- */

static void set_keep_free(size_t bytes)
{
    ValueData data = { .type = VALUE_UNSIGNED, .unsigned_number = bytes };
    PartValue value;

    CHECK(part_value_find(part_find("ramdisk"), "keep_free", &value));
    CHECK(part_value_change(&value, &data) == OK);
}

static void test_full(void)
{
    enum { SIZE = 100000 };
    char *text = mem_alloc(SIZE + 1);
    Database *db;

    memset(text, 'a', SIZE);
    text[SIZE] = '\0';
    put_file("small", "a = 1\n");
    db = open_file("small", OPEN_WRITE);
    CHECK(db_set_text(db, "a", text) == OK);
    set_keep_free(mem_free_size());
    CHECK(db_flush(db) == ERROR_FILE_NO_SPACE && file_is("small", "a = 1\n"));
    set_keep_free(2 * MB);
    CHECK(db_flush(db) == OK); /* the same changes */
    set_keep_free(mem_free_size());
    CHECK(db_set_text(db, "b", text) == OK && db_flush(db) == ERROR_FILE_NO_SPACE);
    db_undo(db);
    CHECK(type_error(db, "b") == ERROR_NOT_FOUND && db_close(db) == OK);
    set_keep_free(2 * MB);
    remove_file("small");
    mem_free(text);
}

static void test_large(void)
{
    char *text = mem_alloc(MB + 2);
    Database *db;

    CHECK(text != NULL);
    if (!text)
        return;
    memset(text, ' ', MB + 1);
    text[MB + 1] = '\0';
    put_file("large", text);
    CHECK(open_error("large", OPEN_READ, NULL) == ERROR_FILE_TOO_BIG);
    text[MB] = '\0';
    put_file("large", text);
    db = open_file("large", OPEN_WRITE);
    memset(text, 'a', MB);
    CHECK(db_set_text(db, "a", text) == OK && db_flush(db) == ERROR_FILE_TOO_BIG);
    CHECK(db_close(db) == ERROR_FILE_TOO_BIG);
    remove_file("large");
    mem_free(text);
}

/* ---- Only in one place ---- */

static void test_rom(void)
{
    Database *db;
    Error e = db_open("/rom/settings.toml", OPEN_READ, &db, NULL, 0);

    /* The Nano has the daily one. */
    if (e == ERROR_GONE || e == ERROR_FILE_NOT_FOUND) {
        log_info("test", "not the tests' image of /rom");
        return;
    }
    CHECK(e == OK && int_of(db, "sound/volume") == 70 && comment_is(db, "sound/volume", "In percent"));
    CHECK(db_set_int(db, "sound/volume", 1) == ERROR_FILE_READ_ONLY && db_close(db) == OK);
    CHECK(db_open("/rom/settings.toml", OPEN_WRITE, &db, NULL, 0) == ERROR_FILE_READ_ONLY && !db);
}

static void test_card_gone(void)
{
    Database *db, *emptied;
    Keys *keys;

    put_file("gone", "a = 1\n");
    db = open_file("gone", OPEN_WRITE);
    emptied = open_file("gone", OPEN_WRITE | OPEN_EMPTY);
    CHECK(db_set_int(db, "a", 2) == OK && db_keys_start(db, "", &keys) == OK);
    take_out(&cards[0]);
    /* Not only !exists: fs refuses the file a moment before the resolver knows. */
    WAIT_SOON(open_error("gone", OPEN_READ, NULL) == ERROR_FILE_NOT_FOUND);
    CHECK(type_error(db, "a") == ERROR_GONE && db_set_int(db, "a", 3) == ERROR_GONE);
    CHECK(db_keys_next(keys, NULL, 0, &(DbValue){ 0 }) == ERROR_GONE && db_flush(db) == ERROR_GONE);
    db_keys_end(keys);
    CHECK(db_close(db) == ERROR_GONE && db_close(emptied) == ERROR_GONE);
    put_in(&cards[0]);
    WAIT_SOON(exists("gone"));
    CHECK(file_is("gone", "a = 1\n"));
    remove_file("gone");
}

/* ---- Leaks and speed ---- */

static void test_leaks(void)
{
    size_t before = 0;

    for (int i = 0; i < 51; i++) {
        if (i == 1) /* the first may leave something for the next ones */
            before = mem_free_size();
        test_bad();
        test_emptying();
        test_moves();
    }
    CHECK(mem_free_size() + 4096 > before);
}

/* For the log only: a settings file of 2 KB. */
static void measure(void)
{
    enum { TIMES = 20 };
    Database *db = open_file("speed", OPEN_WRITE | OPEN_NEW);
    char key[24];
    uint64_t start;

    for (int i = 0; i < 100; i++) { /* 20 bytes each */
        snprintf(key, sizeof key, "a_setting_%03d", i);
        CHECK(db_set_int(db, key, 100 + i) == OK);
    }
    CHECK(db_close(db) == OK);
    start = time_now_us();
    db = open_file("speed", OPEN_WRITE);
    uint64_t opening = time_now_us() - start;
    start = time_now_us();
    for (int i = 0; i < TIMES; i++)
        CHECK(db_set_int(db, "a_setting_050", i) == OK && db_flush(db) == OK);
    log_info("test", "%s: 2 KB of settings: open %u us, save %u us", folder, (unsigned)opening,
             (unsigned)((time_now_us() - start) / TIMES));
    CHECK(db_close(db) == OK);
    remove_file("speed");
}

static void test_files_in(const char *where)
{
    folder = where;
    test_toml();
    test_json();
    test_new();
    test_date();
    test_bad();
    test_emptying();
    test_shared();
    test_names();
    test_other_roots();
    test_moves();
    test_threads();
    test_large();
    test_leaks();
    measure();
}

void kernel_main(void)
{
    make_card(&cards[0], 8000, 2); /* 4 MB */
    resolver_init();
    fs_init();
    ramdisk_init();
    rom_init();
    drivers_start(drivers);
    fs_start();
    test_files_in("/tmp");
    test_full();
    test_rom();
    put_in(&cards[0]);
    WAIT_SOON(card_next(NULL) != NULL);
    test_files_in("/sd");
    test_card_gone();
    drivers_stop();
    test_end();
}
