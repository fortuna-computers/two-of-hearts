/* Copies and moves of files and links, between /tmp, /rom and cards in memory. */
#include "copy.h"

#include "block.h"
#include "card-files.h"
#include "database.h"
#include "log.h"
#include "memory-cards.h"
#include "platform_limits.h"
#include "ramdisk.h"
#include "resolver.h"
#include "rom.h"

#define STACK 16384
#define MB (1024 * 1024)
#define DATE "2026-12-28T12:34:56.000000Z"

/* ---- Files ---- */

static uint8_t byte_at(size_t position, int seed)
{
    return (uint8_t)(position * 7 + position / 251 + (size_t)seed);
}

static void make_file(const char *path, size_t size, int seed)
{
    uint8_t *data = mem_alloc(size + 1);
    Block *file;

    CHECK(data != NULL);
    for (size_t i = 0; i < size; i++)
        data[i] = byte_at(i, seed);
    CHECK(block_open(path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &file) == OK);
    CHECK(block_write(file, 0, data, size, NULL) == OK && block_close(file) == OK);
    mem_free(data);
}

/* Has it this size and these bytes? */
static bool block_is(Block *file, size_t size, int seed)
{
    uint8_t *data = mem_alloc(size + 1);
    size_t got;
    bool same = data && block_read(file, 0, data, size + 1, &got) == OK && got == size;

    for (size_t i = 0; i < size && same; i++)
        same = data[i] == byte_at(i, seed);
    mem_free(data);
    return same;
}

static bool file_is(const char *path, size_t size, int seed)
{
    Block *file;

    if (block_open(path, OPEN_READ, &file) != OK)
        return false;
    bool same = block_is(file, size, seed);
    return block_close(file) == OK && same;
}

/* ---- Folders ---- */

static Database *open_folder(const char *path)
{
    Database *db;

    CHECK(db_open(path, OPEN_WRITE, &db, NULL, 0) == OK);
    return db;
}

/* By the folder, so that a link counts too. */
static bool is_there(const char *folder, const char *key)
{
    Database *db = open_folder(folder);
    DbType type;
    bool there = db_get_type(db, key, &type) == OK;

    CHECK(db_close(db) == OK);
    return there;
}

static void remove_name(const char *folder, const char *key)
{
    Database *db = open_folder(folder);
    char mark[300];

    snprintf(mark, sizeof mark, "%s/read_only", key);
    CHECK(db_set_bool(db, mark, false) == OK && db_remove(db, key) == OK && db_close(db) == OK);
}

static void make(const char *folder, const char *key, const char *type, const char *target)
{
    Database *db = open_folder(folder);
    char inside[300];

    CHECK(db_set_empty(db, key, DB_OBJECT) == OK);
    snprintf(inside, sizeof inside, "%s/type", key);
    CHECK(db_set_text(db, inside, type) == OK);
    snprintf(inside, sizeof inside, "%s/to", key);
    if (target)
        CHECK(db_set_text(db, inside, target) == OK);
    CHECK(db_close(db) == OK);
}

static void mark(const char *folder, const char *key, bool executable, bool read_only)
{
    Database *db = open_folder(folder);
    char inside[300];

    snprintf(inside, sizeof inside, "%s/date", key);
    CHECK(db_set_text(db, inside, DATE) == OK);
    if (executable) {
        snprintf(inside, sizeof inside, "%s/executable", key);
        CHECK(db_set_bool(db, inside, true) == OK);
    }
    snprintf(inside, sizeof inside, "%s/read_only", key);
    CHECK(db_set_bool(db, inside, read_only) == OK && db_close(db) == OK);
}

static bool has_marks(const char *folder, const char *key, bool executable, bool read_only,
                      bool same_date)
{
    Database *db = open_folder(folder);
    char inside[300], date[40];
    bool found_executable = false, found_read_only;

    snprintf(inside, sizeof inside, "%s/date", key);
    CHECK(db_get_text(db, inside, date, sizeof date, NULL) == OK);
    snprintf(inside, sizeof inside, "%s/executable", key);
    Error e = db_get_bool(db, inside, &found_executable);
    CHECK(e == OK || e == ERROR_NOT_FOUND); /* a link has none */
    snprintf(inside, sizeof inside, "%s/read_only", key);
    CHECK(db_get_bool(db, inside, &found_read_only) == OK && db_close(db) == OK);
    return found_executable == executable && found_read_only == read_only &&
           (strcmp(date, DATE) == 0) == same_date;
}

static bool leads_to(const char *folder, const char *key, const char *expected)
{
    Database *db = open_folder(folder);
    char inside[300], target[100];

    snprintf(inside, sizeof inside, "%s/to", key);
    Error e = db_get_text(db, inside, target, sizeof target, NULL);
    CHECK(db_close(db) == OK);
    return e == OK && strcmp(target, expected) == 0;
}

/* No part of a copy is left. */
static bool is_clean(const char *folder)
{
    static char name[NAME_SIZE];
    Database *db = open_folder(folder);
    DbValue value = { 0 };
    Keys *keys;
    bool clean = true;

    CHECK(db_keys_start(db, "", &keys) == OK);
    while (db_keys_next(keys, name, sizeof name, &value) == OK)
        clean &= !strstr(name, ".copying");
    db_keys_end(keys);
    CHECK(db_close(db) == OK);
    return clean;
}

static bool all_clean(void)
{
    return is_clean("/tmp") && is_clean("/sd") && is_clean("/sd2");
}

static void wait_for(const char *path)
{
    OpenResource *open = NULL;

    WAIT_SOON(resolver_open(path, OPEN_READ, &open) == OK);
    CHECK(open != NULL);
    resolver_close(open);
}

/* ---- Tests ---- */

static const char *const places[] = { "/tmp", "/sd", "/sd2" };

/* Every pair of places, and within each. */
static void test_places(void)
{
    static const size_t sizes[] = { 0, 1, COPY_BUFFER_SIZE, COPY_BUFFER_SIZE + 1 };
    char from[40], to[40];

    for (int pair = 0; pair < 9; pair++)
        for (size_t i = 0; i < 4; i++) {
            const char *one = places[pair / 3], *other = places[pair % 3];
            CopyProgress progress = COPY_PROGRESS_START;
            bool executable = i & 1, read_only = i & 2;
            int64_t size = (int64_t)sizes[i];

            snprintf(from, sizeof from, "%s/a", one);
            snprintf(to, sizeof to, "%s/b", other);
            make_file(from, sizes[i], pair);
            mark(one, "a", executable, read_only);
            CHECK(files_copy(from, to, false, &progress) == OK);
            CHECK(progress.done == size && progress.total == size &&
                  progress.state == COPY_FINISHING && !copy_cancel(&progress));
            CHECK(file_is(to, sizes[i], pair) && file_is(from, sizes[i], pair));
            CHECK(has_marks(other, "b", executable, read_only, false));
            CHECK(has_marks(one, "a", executable, read_only, true));
            remove_name(other, "b");

            progress = (CopyProgress)COPY_PROGRESS_START;
            CHECK(files_move(from, to, false, &progress) == OK);
            CHECK(progress.state == (one == other ? COPY_PREPARING : COPY_FINISHING));
            CHECK(file_is(to, sizes[i], pair) && !is_there(one, "a"));
            CHECK(has_marks(other, "b", executable, read_only, true));
            remove_name(other, "b");
        }
    make_file("/tmp/a", MB, 1);
    CHECK(files_copy("/tmp/a", "/sd/b", false, NULL) == OK && file_is("/sd/b", MB, 1));
    CHECK(files_move("/sd/b", "/sd2/b", false, NULL) == OK && file_is("/sd2/b", MB, 1));
    remove_name("/tmp", "a");
    remove_name("/sd2", "b");
    CHECK(all_clean());
}

/* It can be read, but nothing goes away from it: known before anything is copied. */
static void test_read_only_places(void)
{
    CopyProgress progress = COPY_PROGRESS_START;
    static const char *const from[] = { "/rom/large.bin", "/sd3/a" };

    for (int i = 0; i < 2; i++) {
        CHECK(files_move(from[i], "/tmp/a", false, &progress) == ERROR_FILE_READ_ONLY);
        CHECK(progress.state == COPY_PREPARING && progress.done == 0 && !is_there("/tmp", "a"));
        CHECK(files_copy(from[i], "/tmp/a", false, NULL) == OK && is_there("/tmp", "a"));
        CHECK(files_copy("/tmp/a", i ? "/sd3/b" : "/rom/b", false, NULL) == ERROR_FILE_READ_ONLY);
        CHECK(files_move("/tmp/a", i ? "/sd3/b" : "/rom/b", false, NULL) == ERROR_FILE_READ_ONLY);
        remove_name("/tmp", "a");
    }
}

static void test_replace(void)
{
    Block *old;

    make_file("/tmp/new", 1000, 1);
    make_file("/sd/old", 2000, 2);
    CHECK(files_copy("/tmp/new", "/sd/old", false, NULL) == ERROR_FILE_EXISTS);
    CHECK(files_move("/tmp/new", "/sd/old", false, NULL) == ERROR_FILE_EXISTS);
    CHECK(block_open("/sd/old", OPEN_READ, &old) == OK);
    CHECK(files_copy("/tmp/new", "/sd/old", true, NULL) == OK && file_is("/sd/old", 1000, 1));
    CHECK(block_is(old, 2000, 2) && block_close(old) == OK);

    mark("/sd", "old", false, true);
    CHECK(files_copy("/tmp/new", "/sd/old", true, NULL) == ERROR_FILE_READ_ONLY);
    CHECK(files_move("/tmp/new", "/sd/old", true, NULL) == ERROR_FILE_READ_ONLY);
    make("/sd", "folder", "folder", NULL);
    CHECK(files_copy("/tmp/new", "/sd/folder", false, NULL) == ERROR_FILE_EXISTS);
    CHECK(files_copy("/tmp/new", "/sd/folder", true, NULL) == ERROR_FILE_IS_FOLDER);
    CHECK(files_move("/tmp/new", "/sd/folder", true, NULL) == ERROR_FILE_IS_FOLDER);
    CHECK(files_copy("/sd/folder", "/tmp/x", false, NULL) == ERROR_FILE_IS_FOLDER);
    CHECK(files_move("/sd/folder", "/tmp/x", false, NULL) == ERROR_FILE_IS_FOLDER);
    remove_name("/sd", "old");
    remove_name("/sd", "folder");

    /* Onto itself. */
    CHECK(files_copy("/tmp/new", "/tmp/new", true, NULL) == ERROR_BAD_REQUEST);
    CHECK(files_move("/tmp/new", "/tmp/new", true, NULL) == ERROR_BAD_REQUEST);
    make("/tmp", "link", "link", "new");
    CHECK(files_copy("/tmp/new", "/tmp/link", true, NULL) == ERROR_BAD_REQUEST);
    CHECK(files_copy("/tmp/link", "/tmp/new", true, NULL) == ERROR_BAD_REQUEST);
    CHECK(files_move("/tmp/link", "/tmp/new", true, NULL) == ERROR_BAD_REQUEST);
    make_file("/sd/name", 10, 3);
    CHECK(files_copy("/sd/name", "/sd/NAME", true, NULL) == ERROR_BAD_REQUEST);
    CHECK(files_move("/sd/name", "/sd/NAME", false, NULL) == OK && file_is("/sd/name", 10, 3));
    CHECK(file_is("/tmp/new", 1000, 1) && all_clean());
    remove_name("/tmp", "new");
    remove_name("/tmp", "link");
    remove_name("/sd", "name");
}

static void test_links(void)
{
    make_file("/sd/file", 500, 4);
    mark("/sd", "file", true, true);
    make("/tmp", "one", "link", "two");
    make("/tmp", "two", "link", "/sd/file");
    make("/tmp", "nowhere", "link", "/sd/none");
    make("/tmp", "circle", "link", "circle");
    mark("/tmp", "nowhere", false, true);

    CHECK(files_copy("/tmp/one", "/sd2/file", false, NULL) == OK && file_is("/sd2/file", 500, 4));
    CHECK(has_marks("/sd2", "file", true, true, false));
    CHECK(files_copy("/tmp/nowhere", "/sd2/x", false, NULL) == ERROR_FILE_NOT_FOUND);
    CHECK(files_copy("/tmp/circle", "/sd2/x", false, NULL) == ERROR_FILE_TOO_MANY_LINKS);
    CHECK(files_move("/tmp/nowhere", "/sd2/nowhere", false, NULL) == OK);
    CHECK(leads_to("/sd2", "nowhere", "/sd/none") && has_marks("/sd2", "nowhere", false, true, true));
    CHECK(!is_there("/tmp", "nowhere"));
    CHECK(files_move("/tmp/circle", "/tmp/circle2", false, NULL) == OK);
    CHECK(leads_to("/tmp", "circle2", "circle"));

    /* To another card, onto the file it leads to. */
    CHECK(files_move("/tmp/two", "/sd/file", true, NULL) == ERROR_BAD_REQUEST);
    CHECK(file_is("/sd/file", 500, 4) && leads_to("/tmp", "two", "/sd/file") && all_clean());
    remove_name("/sd", "file");
    remove_name("/sd2", "file");
    remove_name("/sd2", "nowhere");
    remove_name("/tmp", "one");
    remove_name("/tmp", "two");
    remove_name("/tmp", "circle2");
}

static void test_bad_paths(void)
{
    static const struct {
        const char *from, *to;
        Error copy, move;
    } bad[] = {
        { "/dev/sd", "/tmp/x", ERROR_FILE_IS_FOLDER, ERROR_FILE_IS_FOLDER },
        { "/", "/tmp/x", ERROR_FILE_IS_FOLDER, ERROR_BAD_REQUEST },
        { "/tmp/none", "/tmp/x", ERROR_FILE_NOT_FOUND, ERROR_FILE_NOT_FOUND },
        { "/tmp/a", "/tmp/none/x", ERROR_FILE_NOT_FOUND, ERROR_FILE_NOT_FOUND },
        { "/tmp/a", "/tmp/a/x", ERROR_FILE_NOT_FOLDER, ERROR_FILE_NOT_FOLDER },
        { "/tmp/a", "/", ERROR_BAD_REQUEST, ERROR_BAD_REQUEST },
        { "/tmp/a", "/tmp/..", ERROR_BAD_REQUEST, ERROR_BAD_REQUEST },
        { "/tmp/a", "/tmp/.", ERROR_BAD_REQUEST, ERROR_BAD_REQUEST },
        { "/tmp/a", "tmp/x", ERROR_FILE_BAD_NAME, ERROR_FILE_BAD_NAME },
        { "/tmp/a", "/sd/x?", ERROR_FILE_BAD_NAME, ERROR_FILE_BAD_NAME },
    };

    make_file("/tmp/a", 10, 1);
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK(files_copy(bad[i].from, bad[i].to, true, NULL) == bad[i].copy);
        CHECK(files_move(bad[i].from, bad[i].to, true, NULL) == bad[i].move);
    }
    CHECK(file_is("/tmp/a", 10, 1) && all_clean());
    remove_name("/tmp", "a");
}

/* The names of the parts of copies too. */
static void test_names(void)
{
    static char from[300], to[300], key[300];

    make_file("/tmp/~a~1", 10, 1);
    CHECK(files_copy("/tmp/~a~1", "/sd/b~/", false, NULL) == OK && file_is("/sd/b~", 10, 1));
    CHECK(files_move("/sd/b~", "/sd2/~0", false, NULL) == OK && file_is("/sd2/~0", 10, 1));
    remove_name("/sd2", "~00");
    remove_name("/tmp", "~0a~01");

    snprintf(from, sizeof from, "/tmp/%s", NAME_255);
    snprintf(to, sizeof to, "/sd/%s", NAME_255);
    make_file(from, 10, 2);
    CHECK(files_copy(from, to, false, NULL) == OK && file_is(to, 10, 2));
    snprintf(key, sizeof key, "%s", NAME_255);
    remove_name("/sd", key);

    /* What an earlier power cut left stays. */
    make_file("/sd/b.copying", 5, 3);
    make("/sd", "b.copying2", "link", "x");
    CHECK(files_copy(from, "/sd/b", false, NULL) == OK && file_is("/sd/b", 10, 2));
    CHECK(files_move(from, "/sd/b", true, NULL) == OK && file_is("/sd/b.copying", 5, 3));
    make("/tmp", "l", "link", "y");
    CHECK(files_move("/tmp/l", "/sd/b", true, NULL) == OK && leads_to("/sd", "b", "y"));
    CHECK(!is_there("/sd", "b.copying3"));
    remove_name("/sd", "b");
    remove_name("/sd", "b.copying");
    remove_name("/sd", "b.copying2");
    CHECK(all_clean());
}

/* ---- During a copy ---- */

typedef struct {
    const char *from, *to;
    bool replace, moves;
    CopyProgress progress;
    atomic_int result; /* -1: not yet */
} Work;

static void do_work(void *arg)
{
    Work *w = arg;

    atomic_store(&w->result, w->moves ? files_move(w->from, w->to, w->replace, &w->progress)
                                      : files_copy(w->from, w->to, w->replace, &w->progress));
}

static void start_work(Work *w)
{
    w->progress = (CopyProgress)COPY_PROGRESS_START;
    atomic_store(&w->result, -1);
    CHECK(thread_create("copier", do_work, w, STACK, PRIORITY_NORMAL) != NULL);
}

static Error end_of(Work *w)
{
    WAIT_SOON(atomic_load(&w->result) != -1);
    return (Error)atomic_load(&w->result);
}

static void test_no_space(void)
{
    make_file("/sd2/fill", 2 * MB, 1);
    make_file("/tmp/a", MB, 2);
    CHECK(files_copy("/tmp/a", "/sd2/a", false, NULL) == ERROR_FILE_NO_SPACE);
    CHECK(files_move("/tmp/a", "/sd2/a", false, NULL) == ERROR_FILE_NO_SPACE);
    CHECK(file_is("/tmp/a", MB, 2) && !is_there("/sd2", "a") && all_clean());
    remove_name("/sd2", "fill");

    /* One sector can't be written. */
    atomic_store(&bad_sector, 1000);
    CHECK(files_move("/tmp/a", "/sd2/a", false, NULL) == ERROR_DISK_DAMAGED);
    atomic_store(&bad_sector, 0);
    CHECK(file_is("/tmp/a", MB, 2) && !is_there("/sd2", "a") && all_clean());
    remove_name("/tmp", "a");
}

/* The card of `from` goes away in the middle, and then that of `to`. */
static void test_card_out(void)
{
    Work w = { .from = "/sd/a", .to = "/tmp/a", .moves = true };

    make_file("/sd/a", MB, 1);
    atomic_store(&cards[0].slow, true);
    for (int i = 0; i < 2; i++) {
        w.to = i ? "/sd2/a" : "/tmp/a";
        start_work(&w);
        WAIT_SOON(atomic_load(&w.progress.done) > 0);
        take_out(&cards[i]);
        CHECK(end_of(&w) == ERROR_GONE);
        put_in(&cards[i]);
        wait_for(i ? "/sd2" : "/sd");
        CHECK(!is_there(i ? "/sd2" : "/tmp", "a"));
        CHECK(is_there("/sd", "a"));
    }
    atomic_store(&cards[0].slow, false);
    CHECK(file_is("/sd/a", MB, 1) && is_clean("/tmp"));
    if (is_there("/sd2", "a.copying")) /* it couldn't be removed */
        remove_name("/sd2", "a.copying");
    remove_name("/sd", "a");
}

static void test_cancel(void)
{
    Work w = { .from = "/sd/a", .to = "/sd2/a", .moves = true };
    unsigned cancelled = 0;

    make_file("/sd/a", MB / 2, 1);
    w.progress = (CopyProgress)COPY_PROGRESS_START; /* before it begins */
    CHECK(copy_cancel(&w.progress) && copy_cancel(&w.progress));
    CHECK(files_copy(w.from, w.to, false, &w.progress) == ERROR_CANCELLED);
    CHECK(files_move(w.from, w.to, false, &w.progress) == ERROR_CANCELLED);
    CHECK(files_move(w.from, "/sd/b", false, &w.progress) == ERROR_CANCELLED);
    CHECK(is_there("/sd", "a") && !is_there("/sd", "b"));

    atomic_store(&cards[0].slow, true); /* in the middle */
    start_work(&w);
    WAIT_SOON(atomic_load(&w.progress.done) > 0);
    CHECK(copy_cancel(&w.progress) && end_of(&w) == ERROR_CANCELLED);
    atomic_store(&cards[0].slow, false);
    CHECK(w.progress.done < w.progress.total && file_is("/sd/a", MB / 2, 1));
    CHECK(!is_there("/sd2", "a") && all_clean());

    for (int i = 0; i < 30; i++) { /* at any moment, the end too */
        start_work(&w);
        WAIT_SOON(atomic_load(&w.progress.done) >= MB / 60 * i || atomic_load(&w.result) != -1);
        bool in_time = copy_cancel(&w.progress);
        CHECK(end_of(&w) == (in_time ? ERROR_CANCELLED : OK));
        CHECK(file_is(in_time ? w.from : w.to, MB / 2, 1));
        CHECK(!is_there(in_time ? "/sd2" : "/sd", "a") && all_clean());
        cancelled += in_time;
        if (!in_time)
            CHECK(files_move(w.to, w.from, false, NULL) == OK);
    }
    CHECK(cancelled > 0);
    remove_name("/sd", "a");
}

/* Each has its own temporary file, and the last one stays. */
static void test_same_name(void)
{
    static Work works[4];
    static char names[4][20];

    for (int i = 0; i < 4; i++) {
        snprintf(names[i], sizeof names[i], "/tmp/%d", i);
        make_file(names[i], 100000, i);
    }
    for (int round = 0; round < 10; round++) {
        const char *to = round % 2 ? "/sd/same" : "/tmp/same";
        int found = 0;

        for (int i = 0; i < 4; i++) {
            works[i] = (Work){ .from = names[i], .to = to, .replace = true };
            start_work(&works[i]);
        }
        for (int i = 0; i < 4; i++)
            CHECK(end_of(&works[i]) == OK);
        for (int i = 0; i < 4; i++)
            found += file_is(to, 100000, i);
        CHECK(found == 1 && all_clean());
    }
    for (int i = 0; i < 4; i++)
        remove_name("/tmp", names[i] + 5);
    remove_name("/tmp", "same");
    remove_name("/sd", "same");
}

void kernel_main(void)
{
    make_card(&cards[0], 5000, 2);
    make_card(&cards[1], 5000, 2);
    make_card(&cards[2], 1000, 1);
    resolver_init();
    fs_init();
    ramdisk_init();
    rom_init();
    drivers_start(drivers);
    fs_start();
    for (int i = 0; i < 3; i++) {
        static const char *const paths[] = { "/sd", "/sd2", "/sd3" };

        put_in(&cards[i]);
        wait_for(paths[i]);
    }
    make_file("/sd3/a", 1000, 1);
    take_out(&cards[2]);
    cards[2].read_only = true;
    WAIT_SOON(strcmp(fs_next("sd2") ? fs_next("sd2") : "", "sd3") != 0);
    put_in(&cards[2]);
    wait_for("/sd3");

    size_t free_before = mem_free_size();
    test_places();
    test_read_only_places();
    test_replace();
    test_links();
    test_bad_paths();
    test_names();
    test_no_space();
    test_card_out();
    test_cancel();
    test_same_name();
    thread_sleep(100);
    /* The Nano gives back the stacks of the last threads only when others come. */
    CHECK(mem_free_size() + 5 * STACK > free_before);
    drivers_stop();
    test_end();
}
