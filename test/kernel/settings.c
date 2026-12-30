/* The module settings: /settings with its defaults in the tests' image of /rom, and a card in memory. */
#include "database-values.h"

#include <stdlib.h>

#include "block.h"
#include "card-files.h"
#include "clock.h"
#include "log.h"
#include "memory-cards.h"
#include "rom.h"
#include "settings/settings.h"
#include "stream.h"

#define STACK 16384

/* What test/make-rom.sh puts in /rom/settings/test. */
#define DEFAULTS "# How loud\nvolume = 70\nlist = [1, 2]\n\n[window]\n# In pixels\nwidth = 640\nheight = 480\n"

#define USER "/sd/settings/test"

/* ---- Help ---- */

static Error try_put(const char *path, const char *text)
{
    Stream *stream;
    Error e = stream_open(path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &stream, 0);

    if (e != OK)
        return e;
    e = stream_write(stream, text, strlen(text), NULL, 0);
    Error closed = stream_close(stream);
    return e == OK ? closed : e;
}

static void put_file(const char *path, const char *text)
{
    CHECK(try_put(path, text) == OK);
}

/* Is this all of the text at the path, of a file or database? NULL: nothing is there. */
static bool file_is(const char *path, const char *text)
{
    static char got[1024];
    Stream *stream;
    size_t size = 0;
    Error e = stream_open(path, OPEN_READ, &stream, 0);

    if (e != OK)
        return !text && e == ERROR_FILE_NOT_FOUND;
    e = stream_read(stream, got, sizeof got - 1, &size, 0);
    CHECK(e == OK || e == ERROR_STREAM_END);
    CHECK(stream_close(stream) == OK);
    got[size] = '\0';
    bool same = text && strcmp(got, text) == 0;
    if (!same) {
        test_print("found: ");
        test_print(got);
        test_print("\n");
    }
    return same;
}

/* to NULL: a folder; or else a link. */
static void create(const char *folder, const char *name, const char *to)
{
    Database *db = open_db(folder, OPEN_WRITE);
    char key[32];

    CHECK(db_set_empty(db, name, DB_OBJECT) == OK);
    snprintf(key, sizeof key, "%s/type", name);
    CHECK(db_set_text(db, key, to ? "link" : "folder") == OK);
    snprintf(key, sizeof key, "%s/to", name);
    CHECK(!to || db_set_text(db, key, to) == OK);
    CHECK(db_close(db) == OK);
}

static Error remove_in(const char *folder, const char *name)
{
    Database *db = open_db(folder, OPEN_WRITE);
    Error e = db_remove(db, name);

    if (e == OK)
        e = db_flush(db);
    db_abandon(db);
    return e;
}

static void remove_user_file(void)
{
    CHECK(remove_in("/sd/settings", "test") == OK);
}

static Error set_and_flush(Database *db, const char *key, int64_t value)
{
    Error e = db_set_int(db, key, value);

    if (e == OK)
        e = db_flush(db);
    if (e != OK)
        db_undo(db);
    return e;
}

/* How many times the log has this. */
static unsigned logged(const char *text)
{
    char *all = mem_alloc(65537);
    unsigned count = 0;

    all[log_read(all, 65536)] = '\0';
    for (const char *at = all; (at = strstr(at, text)); at++)
        count++;
    mem_free(all);
    return count;
}

static void card_in(void)
{
    put_in(&cards[0]);
    WAIT_SOON(card_next(NULL) != NULL);
    CHECK(type_is(open_db("/", OPEN_READ), "sd", DB_OBJECT)); /* never closed: it holds nothing */
}

static bool card_is_gone(void)
{
    Database *db = NULL;
    Error e = db_open("/sd", OPEN_READ, &db, NULL, 0);

    if (db)
        db_abandon(db);
    return e == ERROR_FILE_NOT_FOUND;
}

static void card_out(void)
{
    take_out(&cards[0]);
    WAIT_SOON(card_is_gone());
}

/* ---- Without a card ---- */

static void test_no_card(void)
{
    Database *db = open_db("/settings/test", OPEN_WRITE), *empty;

    CHECK(int_of(db, "volume") == 70 && int_of(db, "window/width") == 640 && comment_is(db, "volume", "How loud"));
    CHECK(set_and_flush(db, "volume", 40) == ERROR_SETTINGS_NO_CARD && int_of(db, "volume") == 70);
    CHECK(file_is("/settings/test", DEFAULTS));

    empty = open_db("/settings/nobody", OPEN_WRITE);
    CHECK(type_is(empty, "", DB_OBJECT) && type_error(empty, "a") == ERROR_NOT_FOUND);
    CHECK(db_set_int(empty, "a", 1) == OK && db_close(empty) == ERROR_SETTINGS_NO_CARD);
    CHECK(strcmp(error_text(ERROR_SETTINGS_NO_CARD), "no card to save the settings on") == 0);

    /* The card comes, and the same flush works. */
    CHECK(db_set_int(db, "volume", 40) == OK && db_flush(db) == ERROR_SETTINGS_NO_CARD);
    card_in();
    CHECK(file_is("/sd/settings/test", NULL));
    CHECK(db_flush(db) == OK && int_of(db, "volume") == 40 && db_close(db) == OK);
    CHECK(file_is(USER, "volume = 40\n"));
}

/* ---- Both layers ---- */

/* With the file of test_no_card. */
static void test_changes(void)
{
    Database *db = open_db("/settings/test", OPEN_WRITE), *other = open_db("/settings/test", OPEN_READ);

    CHECK(int_of(other, "volume") == 40 && int_of(other, "window/height") == 480);
    CHECK(set_and_flush(db, "window/width", 800) == OK && int_of(other, "window/width") == 800);
    CHECK(file_is(USER, "volume = 40\n\n[window]\nwidth = 800\n"));
    CHECK(file_is("/settings/test", "# How loud\nvolume = 40\nlist = [1, 2]\n\n[window]\n# In pixels\n"
                                    "width = 800\nheight = 480\n"));
    CHECK(db_remove(db, "volume") == OK && db_flush(db) == OK && int_of(other, "volume") == 70);
    CHECK(db_remove(db, "window/width") == OK && db_flush(db) == OK && int_of(db, "window/width") == 640);
    CHECK(file_is(USER, "[window]\n"));

    /* A default can't go away, and nothing is written. */
    put_file(USER, "volume  =  1");
    CHECK(db_remove(db, "list") == OK && db_flush(db) == OK && type_is(db, "list", DB_LIST));
    CHECK(file_is(USER, "volume  =  1"));

    CHECK(set_and_flush(db, "list/0", 9) == OK && int_of(other, "volume") == 1);
    CHECK(file_is(USER, "volume = 1\nlist = [9, 2]\n"));
    CHECK(db_move(db, "volume", db, "loud", false) == OK && db_flush(db) == OK);
    CHECK(int_of(db, "volume") == 70 && int_of(db, "loud") == 1);
    CHECK(db_set_comment(db, "window/height", "Tall") == OK && db_flush(db) == OK);
    CHECK(file_is(USER, "list = [9, 2]\n# How loud\nloud = 1\n\n[window]\n# Tall\nheight = 480\n"));
    CHECK(comment_is(other, "window/height", "Tall") && comment_is(other, "window/width", "In pixels"));
    CHECK(db_close(db) == OK && db_close(other) == OK);

    /* A new one, and capitals. */
    db = open_db("/settings/Editor-2.x", OPEN_WRITE);
    other = open_db("/settings/editor-2.X", OPEN_READ);
    CHECK(database_resource(db) == database_resource(other));
    CHECK(db_set_empty(db, "a", DB_OBJECT) == OK && set_and_flush(db, "a/b", 1) == OK && int_of(other, "a/b") == 1);
    CHECK(db_close(db) == OK && db_close(other) == OK && file_is("/sd/settings/editor-2.x", "[a]\nb = 1\n"));
    CHECK(remove_in("/sd/settings", "editor-2.x") == OK);
    remove_user_file();
}

/* A JSON file needs nothing of its own. */
static void test_json(void)
{
    Database *db = open_db("/settings/x.json", OPEN_WRITE);

    CHECK(set_and_flush(db, "a", 1) == OK && file_is("/sd/settings/x.json", "{\n  \"a\": 1\n}\n"));
    CHECK(db_set_comment(db, "a", "x") == OK && db_flush(db) == ERROR_NOT_SUPPORTED);
    db_undo(db);
    put_file("/sd/settings/x.json", "[1]");
    CHECK(db_close(open_db("/settings/x.json", OPEN_READ)) == OK && type_error(db, "a") == ERROR_NOT_FOUND);
    CHECK(logged("settings: ERROR: /sd/settings/x.json: it isn't an object\n") == 1);
    CHECK(set_and_flush(db, "a", 1) == ERROR_BAD_TEXT && file_is("/sd/settings/x.json", "[1]"));
    CHECK(db_close(db) == OK && remove_in("/sd/settings", "x.json") == OK);
}

static void test_names(void)
{
    static const char *const bad[] = { "a b", "a:b", "é", ".a", "a.", "a~b", "a+", ".", "a*/b" };
    Database *db;
    char path[300] = "/settings/";

    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        snprintf(path, sizeof path, "/settings/%s", bad[i]);
        Error e = db_open(path, OPEN_READ, &db, NULL, 0);
        CHECK(strcmp(bad[i], ".") == 0 ? e == OK : e == ERROR_FILE_BAD_NAME);
        if (e == OK)
            db_abandon(db);
    }
    memset(path + 10, 'a', 256);
    path[266] = '\0';
    CHECK(db_open(path, OPEN_READ, &db, NULL, 0) == ERROR_FILE_BAD_NAME);
    path[265] = '\0';
    db = open_db(path, OPEN_READ);
    CHECK(type_error(db, "a") == ERROR_NOT_FOUND && db_close(db) == OK);
    CHECK(db_open("/settings/system/x", OPEN_READ, &db, NULL, 0) == ERROR_FILE_NOT_FOLDER);
    CHECK(db_open("/settings/secrets", OPEN_READ, &db, NULL, 0) == ERROR_FILE_NOT_FOUND);
    CHECK(db_open("/settings/system", OPEN_WRITE | OPEN_NEW, &db, NULL, 0) == ERROR_FILE_EXISTS);
}

/* ---- Files that are wrong ---- */

static void test_broken(void)
{
    static const char broken[] = "volume = 5\nlist = \n", line[] = "settings: ERROR: /sd/settings/test: line 2 isn't valid\n";
    unsigned before = logged(line);
    Database *db, *other;

    put_file(USER, broken);
    db = open_db("/settings/test", OPEN_WRITE);
    CHECK(int_of(db, "volume") == 70 && logged(line) == before + 1);
    CHECK(int_of(db, "volume") == 70 && logged(line) == before + 1);
    CHECK(set_and_flush(db, "volume", 6) == ERROR_BAD_TEXT && file_is(USER, broken));
    put_file(USER, "volume = 5\n");
    other = open_db("/settings/test", OPEN_READ);
    CHECK(int_of(other, "volume") == 5 && int_of(db, "volume") == 5);
    CHECK(db_close(other) == OK && set_and_flush(db, "volume", 6) == OK && db_close(db) == OK);
    remove_user_file();
}

static void test_read_only(void)
{
    Database *db, *files;

    put_file(USER, "volume = 5\n");
    files = open_db("/sd/settings", OPEN_WRITE);
    CHECK(db_set_bool(files, "test/read_only", true) == OK && db_flush(files) == OK);
    db = open_db("/settings/test", OPEN_WRITE);
    CHECK(set_and_flush(db, "volume", 6) == ERROR_FILE_READ_ONLY && int_of(db, "volume") == 5);
    CHECK(remove_in("/settings", "test") == ERROR_FILE_READ_ONLY);
    CHECK(db_set_bool(files, "test/read_only", false) == OK && db_close(files) == OK);
    CHECK(set_and_flush(db, "volume", 6) == OK && db_close(db) == OK && file_is(USER, "volume = 6\n"));
    remove_user_file();
}

static void test_full(void)
{
    enum { PIECE = 512 };
    static char piece[PIECE];
    Database *db = open_db("/settings/test", OPEN_WRITE);
    Stream *stream;
    char *text = mem_alloc(20001);

    CHECK(set_and_flush(db, "volume", 5) == OK);
    CHECK(stream_open("/sd/filler", OPEN_WRITE | OPEN_CREATE, &stream, 0) == OK);
    while (stream_write(stream, piece, PIECE, NULL, 0) == OK)
        ;
    CHECK(stream_close(stream) == OK);
    memset(text, 'x', 20000);
    text[20000] = '\0';
    CHECK(db_set_text(db, "text", text) == OK && db_flush(db) == ERROR_FILE_NO_SPACE);
    CHECK(file_is(USER, "volume = 5\n") && remove_in("/sd", "filler") == OK);
    CHECK(db_flush(db) == OK && db_remove(db, "text") == OK && db_close(db) == OK && file_is(USER, "volume = 5\n"));
    mem_free(text);
    remove_user_file();
}

/* A link could lead back here. */
static void test_links(void)
{
    static const char ignored[] = "settings: ERROR: /sd/settings/test: ignored, ";
    Database *db;

    create("/sd/settings", "test", "/settings/test");
    db = open_db("/settings/test", OPEN_WRITE);
    CHECK(int_of(db, "volume") == 70 && logged(ignored) == 1);
    CHECK(set_and_flush(db, "volume", 6) == ERROR_WRONG_TYPE && db_close(db) == OK);
    CHECK(remove_in("/settings", "test") == OK); /* only the defaults count, and they are there */
    remove_user_file();
    create("/sd/settings", "test", NULL);
    db = open_db("/settings/test", OPEN_WRITE);
    CHECK(int_of(db, "volume") == 70 && set_and_flush(db, "volume", 6) == ERROR_WRONG_TYPE);
    CHECK(db_close(db) == OK);
    remove_user_file();

    CHECK(remove_in("/sd", "settings") == OK);
    create("/sd", "settings", "/settings");
    db = open_db("/settings/test", OPEN_WRITE);
    CHECK(int_of(db, "volume") == 70 && set_and_flush(db, "volume", 6) == ERROR_WRONG_TYPE);
    CHECK(db_close(db) == OK && db_close(open_db("/settings", OPEN_READ)) == OK);
    CHECK(int_of(open_db("/sd/settings/test", OPEN_READ), "volume") == 70); /* never closed */
    db = open_db("/settings", OPEN_READ);
    CHECK(text_is(db, "test/type", "database") && db_close(db) == OK);
    CHECK(remove_in("/sd", "settings") == OK);
}

/* ---- Others with the file, and other cards ---- */

/* Until it is set, all files have the same date. */
static int64_t test_clock(void)
{
    return CLOCK_UNKNOWN + INT64_C(86400000000) + (int64_t)time_now_us();
}

static void test_beside(void)
{
    Database *db = open_db("/settings/test", OPEN_WRITE), *file, *again;
    Stream *text;

    CHECK(set_and_flush(db, "volume", 1) == OK);
    file = open_db(USER, OPEN_WRITE);
    CHECK(set_and_flush(file, "more", 2) == OK && set_and_flush(db, "volume", 3) == OK);
    CHECK(int_of(file, "volume") == 3 && int_of(db, "more") == 2);
    CHECK(set_and_flush(file, "volume", 4) == OK && int_of(db, "volume") == 3); /* seen when opened again */
    again = open_db("/settings/test", OPEN_READ);
    CHECK(int_of(again, "volume") == 4 && int_of(db, "volume") == 4 && db_close(again) == OK);

    /* From one to the other. */
    CHECK(db_move(file, "more", db, "window/more", false) == OK && db_flush(file) == OK);
    CHECK(int_of(db, "window/more") == 2 && type_error(file, "more") == ERROR_NOT_FOUND);
    CHECK(int_of(file, "window/more") == 2);
    CHECK(db_move(db, "window/more", file, "less", false) == OK && db_flush(db) == OK);
    CHECK(int_of(file, "less") == 2 && int_of(db, "less") == 2 && type_error(file, "window/more") == ERROR_NOT_FOUND);
    CHECK(db_close(file) == OK);

    CHECK(stream_open(USER, OPEN_WRITE | OPEN_END, &text, 0) == OK);
    CHECK(set_and_flush(db, "volume", 5) == ERROR_FILE_BEING_WRITTEN);
    CHECK(stream_close(text) == OK && set_and_flush(db, "volume", 6) == OK && db_close(db) == OK);
    remove_user_file();
}

static void test_cards(void)
{
    Database *db = open_db("/settings/test", OPEN_WRITE), *again;

    CHECK(set_and_flush(db, "volume", 1) == OK && int_of(db, "volume") == 1);
    CHECK(card_unmount(card_next(NULL)) == OK); /* nothing of it is open */
    CHECK(fs_mount("sd") == OK);
    WAIT_SOON(!card_is_gone());
    CHECK(int_of(db, "volume") == 1);

    card_out();
    CHECK(int_of(db, "volume") == 1); /* until somebody opens it */
    again = open_db("/settings/test", OPEN_READ);
    CHECK(int_of(again, "volume") == 70 && int_of(db, "volume") == 70 && db_close(again) == OK);

    /* Another card, whose file has the same size and date, but for luck. */
    cards[0].serial++;
    card_in();
    put_file(USER, "volume = 2\n");
    again = open_db("/settings/test", OPEN_READ);
    CHECK(int_of(db, "volume") == 2 && db_close(again) == OK && db_close(db) == OK);
    remove_user_file();
}

/* ---- Hearing, text and the folder ---- */

static Stream *subscribe(Database *db, const char *key)
{
    Stream *stream = NULL;

    CHECK(db_subscribe(db, key, &stream) == OK && stream);
    if (!stream)
        test_end();
    return stream;
}

static bool heard(Stream *stream)
{
    size_t got;
    Error e = stream_read(stream, NULL, 0, &got, 0);

    CHECK(e == OK || e == ERROR_TIME_LIMIT);
    return e == OK;
}

static void test_hearing(void)
{
    Database *db = open_db("/settings/test", OPEN_WRITE), *settings = open_db("/settings", OPEN_READ);
    Stream *volume = subscribe(db, "volume"), *window = subscribe(db, "window"), *all = subscribe(settings, "");

    CHECK(int_of(db, "volume") == 70);
    CHECK(!heard(volume) && !heard(all));
    CHECK(set_and_flush(db, "volume", 1) == OK && heard(volume) && !heard(window) && heard(all));
    CHECK(set_and_flush(db, "volume", 2) == OK && heard(volume) && !heard(all));
    CHECK(db_remove(db, "volume") == OK && db_flush(db) == OK && heard(volume) && !heard(window));
    CHECK(set_and_flush(db, "volume", 3) == OK && heard(volume));
    CHECK(remove_in("/settings", "test") == OK && heard(volume) && heard(window) && heard(all));
    CHECK(int_of(db, "volume") == 70);
    heard(volume); /* maybe once more, when the file was looked at */

    /* The file is another one: it hears when that is seen. */
    put_file(USER, "volume = 4\n");
    CHECK(!heard(volume) && db_close(open_db("/settings/test", OPEN_READ)) == OK);
    CHECK(int_of(db, "volume") == 4 && heard(volume));
    CHECK(stream_close(volume) == OK && stream_close(window) == OK && stream_close(all) == OK);
    CHECK(db_close(db) == OK && db_close(settings) == OK);
    remove_user_file();
}

/* The text of /settings/test with one piece in place of another. */
static void edit(const char *from, const char *to)
{
    static char text[1024], edited[1024];
    Block *block;
    size_t got;
    int line;

    CHECK(block_open("/settings/test", OPEN_WRITE, &block) == OK);
    CHECK(block_read(block, 0, text, sizeof text - 1, &got) == OK);
    text[got] = '\0';
    const char *at = strstr(text, from);
    CHECK(at != NULL);
    if (!at)
        test_end();
    snprintf(edited, sizeof edited, "%.*s%s%s", (int)(at - text), text, to, at + strlen(from));
    CHECK(block_resize(block, 0) == OK && block_write(block, 0, edited, strlen(edited), NULL) == OK);
    CHECK(block_flush(block, &line) == OK && block_close(block) == OK);
}

static void test_text(void)
{
    edit("height = 480", "height = 500");
    CHECK(file_is(USER, "[window]\nheight = 500\n"));
    edit("# How loud\nvolume = 70\n", ""); /* a default comes back */
    CHECK(file_is(USER, "[window]\nheight = 500\n"));
    edit("volume = 70\n", "volume = 7\nnew = 1\n");
    CHECK(file_is(USER, "volume = 7\nnew = 1\n\n[window]\nheight = 500\n"));
    edit("height = 500\n", "");
    CHECK(file_is(USER, "volume = 7\nnew = 1\n\n[window]\n"));
    remove_user_file();
}

/* All the names, with a space after each. */
static bool names_are(Database *db, const char *expected)
{
    char all[128] = "", name[40];
    DbValue value = { 0 };
    Keys *keys;

    CHECK(db_keys_start(db, "", &keys) == OK);
    while (db_keys_next(keys, name, sizeof name, &value) == OK)
        snprintf(all + strlen(all), sizeof all - strlen(all), "%s ", name);
    db_keys_end(keys);
    if (strcmp(all, expected) != 0)
        test_print(all);
    return strcmp(all, expected) == 0;
}

static void test_folder(void)
{
    Database *db = open_db("/settings", OPEN_WRITE), *test;

    CHECK(names_are(db, "system test "));
    put_file("/sd/settings/Editor", "a = 1\n");
    put_file("/sd/settings/TEST", "volume = 1\n");
    put_file("/sd/settings/.hidden", "");
    put_file("/sd/settings/a b", "");
    put_file("/sd/settings/secrets", "");
    create("/sd/settings", "folder", NULL);
    create("/sd/settings", "link", "Editor");
    CHECK(names_are(db, "system test editor "));
    CHECK(text_is(db, "test/type", "database") && text_is(db, "Editor/type", "database"));
    CHECK(type_error(db, "link") == ERROR_NOT_FOUND && type_error(db, "test/size") == ERROR_NOT_FOUND);

    test = open_db("/settings/test", OPEN_READ);
    CHECK(int_of(test, "volume") == 1);
    CHECK(db_remove(db, "test") == OK && db_remove(db, "EDITOR") == OK && db_flush(db) == OK);
    CHECK(int_of(test, "volume") == 70 && names_are(db, "system test ") && file_is("/sd/settings/editor", NULL));
    CHECK(db_close(test) == OK);

    /* Only defaults: nothing to do. */
    CHECK(db_remove(db, "test") == OK && db_remove(db, "system") == OK && db_flush(db) == OK);
    CHECK(db_remove(db, "nobody") == ERROR_NOT_FOUND);
    CHECK(db_remove(db, "link") == ERROR_NOT_FOUND && db_remove(db, "secrets") == ERROR_NOT_FOUND);
    CHECK(db_set_empty(db, "new", DB_OBJECT) == OK && db_flush(db) == ERROR_NOT_SUPPORTED);
    db_undo(db);
    CHECK(db_move(db, "test", db, "other", false) == OK && db_flush(db) == ERROR_NOT_SUPPORTED);
    db_undo(db);
    CHECK(db_set_bool(db, "test/read_only", true) == OK && db_flush(db) == ERROR_NOT_SUPPORTED);
    db_undo(db);
    CHECK(db_close(db) == OK);

    static const char *const left[] = { ".hidden", "a b", "secrets", "folder", "link" };
    for (size_t i = 0; i < sizeof left / sizeof left[0]; i++)
        CHECK(remove_in("/sd/settings", left[i]) == OK);
}

/* ---- Threads ---- */

#define THREADS 4
#define ROUNDS 25

typedef struct {
    Thread *starter;
    unsigned number;
    atomic_bool done;
} Worker;

static void change_one(void *arg)
{
    Worker *w = arg;
    char key[8];
    Database *db = open_db("/settings/test", OPEN_WRITE);

    snprintf(key, sizeof key, "t%u", w->number);
    for (int i = 0; i < ROUNDS; i++)
        CHECK(set_and_flush(db, key, i) == OK && int_of(db, key) == i && int_of(db, "window/width") == 640);
    CHECK(db_close(db) == OK);
    atomic_store(&w->done, true);
    thread_wake(w->starter);
}

static void test_threads(void)
{
    static Worker workers[THREADS];
    bool done = false;
    Database *db;

    for (unsigned i = 0; i < THREADS; i++) {
        workers[i] = (Worker){ .starter = thread_self(), .number = i };
        CHECK(thread_create("worker", change_one, &workers[i], STACK, PRIORITY_NORMAL) != NULL);
    }
    while (!done) { /* the item comes and goes */
        db = open_db("/settings/test", OPEN_READ);
        CHECK(int_of(db, "volume") == 70 && db_close(db) == OK);
        done = true;
        for (unsigned i = 0; i < THREADS; i++)
            done &= atomic_load(&workers[i].done);
        thread_sleep(1);
    }
    db = open_db("/settings/test", OPEN_READ);
    for (unsigned i = 0; i < THREADS; i++) {
        char key[8];

        snprintf(key, sizeof key, "t%u", i);
        CHECK(int_of(db, key) == ROUNDS - 1);
    }
    CHECK(db_close(db) == OK);
    remove_user_file();
}

static void test_leaks(void)
{
    size_t before = 0;

    for (int i = 0; i < 101; i++) {
        Database *db = open_db("/settings/test", OPEN_WRITE);

        CHECK(set_and_flush(db, "window/width", i) == OK && db_close(db) == OK);
        CHECK(remove_in("/settings", "test") == OK);
        if (i == 0)
            before = mem_free_size();
    }
    size_t after = mem_free_size();
    log_info("test", "free before %u, after %u", (unsigned)before, (unsigned)after);
#ifdef __riscv /* the PC's free memory is that of all programs */
    CHECK(after + 2048 > before);
#endif
}

/* Only for the log. */
static void measure(void)
{
    Database *db = open_db("/settings/test", OPEN_WRITE);
    char key[16];
    uint64_t start;

    for (int i = 0; i < 100; i++) {
        snprintf(key, sizeof key, "number%02d", i);
        CHECK(db_set_int(db, key, 1000000000 + i) == OK);
    }
    CHECK(db_flush(db) == OK);
    start = time_now_us();
    for (int i = 0; i < 10; i++)
        CHECK(set_and_flush(db, "number50", i) == OK);
    log_info("test", "a change in a file of 2 KB: %u us", (unsigned)(time_now_us() - start) / 10);
    start = time_now_us();
    for (int i = 0; i < 10; i++)
        CHECK(db_close(open_db("/settings/test", OPEN_READ)) == OK && int_of(db, "number50") == 9);
    log_info("test", "opening and one value: %u us", (unsigned)(time_now_us() - start) / 10);
    CHECK(db_close(db) == OK);
    remove_user_file();
}

void kernel_main(void)
{
    make_card(&cards[0], 8000, 2); /* 4 MB */
    resolver_init();
    fs_init();
    rom_init();
    settings_init();
    drivers_start(drivers);
    fs_start();
    test_no_card();
    test_changes();
    test_json();
    test_names();
    test_broken();
    test_read_only();
    test_full();
    test_beside();
    test_cards();
    clock_set_source(test_clock);
    test_beside();
    test_cards();
    test_broken();
    test_hearing();
    test_text();
    test_folder();
    test_threads();
    test_leaks();
    measure();
    test_links();
    drivers_stop();
    test_end();
}
