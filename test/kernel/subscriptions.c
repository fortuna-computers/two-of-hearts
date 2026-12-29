/* Hearing of changes: of the values of a module of the test's own, of a file and of folders, in /tmp and in
 * a card in memory. */
#include "database-values.h"

#include "block.h"
#include "fs.h"
#include "log.h"
#include "memory-cards.h"
#include "ramdisk.h"
#include "resolver/waits.h"
#include "stream.h"

#define STACK 16384

/* ---- /dev/fake: "values", and "volume", which changes by itself ---- */

static Values values = VALUES;
static Lock volume_lock;
static int64_t volume;

static Error get_volume(Resource *resource, const char *key, DbValue *value)
{
    (void)resource;
    if (strcmp(key, "volume") != 0)
        return ERROR_NOT_FOUND;
    lock(&volume_lock);
    *value = (DbValue){ .type = DB_INT, .integer = volume };
    unlock(&volume_lock);
    return OK;
}

static Resource volume_resource = { .type = RESOURCE_DATABASE, .get = get_volume }; /* read-only */

static void change_volume(int64_t to)
{
    lock(&volume_lock);
    volume = to;
    resolver_changed(&volume_resource, "volume");
    unlock(&volume_lock);
}

static Error open_fake(void *instance, const char *inside, unsigned how, Resource **resource)
{
    (void)instance;
    (void)how;
    if (strcmp(inside, "values") == 0)
        *resource = &values.resource;
    else if (strcmp(inside, "volume") == 0)
        *resource = &volume_resource;
    else
        return ERROR_FILE_NOT_FOUND;
    return OK;
}

/* ---- Help ---- */

static Stream *subscribe(Database *db, const char *key)
{
    Stream *stream = NULL;

    CHECK(db_subscribe(db, key, &stream) == OK && stream);
    if (!stream)
        test_end();
    return stream;
}

/* Takes the message, if there is one. */
static bool heard(Stream *stream)
{
    size_t got = 5;
    Error e = stream_read(stream, NULL, 0, &got, 0);

    CHECK((e == OK || e == ERROR_TIME_LIMIT) && got == 0);
    return e == OK;
}

static void put_file(const char *path, const char *text)
{
    Stream *stream;

    CHECK(stream_open(path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &stream, 0) == OK);
    if (!stream)
        test_end();
    CHECK(stream_write(stream, text, strlen(text), NULL, 0) == OK && stream_close(stream) == OK);
}

static void remove_file(const char *name)
{
    Database *tmp = open_db("/tmp", OPEN_WRITE);

    CHECK(db_remove(tmp, name) == OK && db_close(tmp) == OK);
}

static atomic_int sleeps;

static bool count_sleep(void)
{
    atomic_fetch_add(&sleeps, 1);
    return false;
}

/* A thread that waits for this one. */
typedef struct {
    Stream *stream;
    Error error;
    atomic_bool over;
} Reader;

static void read_for_ever(void *arg)
{
    Reader *r = arg;

    r->error = stream_read(r->stream, NULL, 0, NULL, FOREVER);
    atomic_store(&r->over, true);
}

/* Returns when it is about to sleep. */
static void start_reading(Reader *r, Stream *stream)
{
    int before = atomic_load(&sleeps);

    r->stream = stream;
    atomic_store(&r->over, false);
    CHECK(thread_create("read", read_for_ever, r, STACK, PRIORITY_NORMAL));
    WAIT_SOON(atomic_load(&sleeps) > before);
    CHECK(atomic_load(&sleeps) > before && !atomic_load(&r->over));
}

static Error finish_reading(Reader *r)
{
    WAIT_SOON(atomic_load(&r->over));
    CHECK(atomic_load(&r->over));
    if (!atomic_load(&r->over))
        test_end();
    return r->error;
}

/* ---- Which keys ---- */

static Error make_change(Database *db, const DbChange *c)
{
    switch (c->action) {
    case DB_SET:
        return db_set_int(db, c->key, 7);
    case DB_REMOVE:
        return db_remove(db, c->key);
    case DB_MOVE:
        return db_move(db, c->key, db, c->new_key, true);
    default:
        return db_set_comment(db, c->key, "comment");
    }
}

static void test_keys(void)
{
#define SET(changed) { .action = DB_SET, .key = changed }
#define REMOVE(changed) { .action = DB_REMOVE, .key = changed }
#define MOVE(from, to) { .action = DB_MOVE, .key = from, .new_key = to }
    static const struct {
        const char *key;
        DbChange change;
        bool heard;
    } cases[] = {
        { "a", SET("a"), true },
        { "a", SET("b"), false },
        { "a", SET("ab"), false }, /* the text begins the same */
        { "ab", SET("a"), false },
        { "a", { .action = DB_COMMENT, .key = "a" }, true },
        { "o/x/y", { .action = DB_COMMENT, .key = "o/x" }, true },
        { "o", SET("o/x/y"), true },
        { "o/x/y", SET("o"), true },
        { "o/x", SET("o/z"), false },
        { "o/x/y", REMOVE("o/x"), true },
        { "o/x", REMOVE("o/z"), false },
        { "", SET("o/x/y"), true },
        { "", REMOVE("a"), true },
        { "a", SET(""), true },
        { "", SET(""), true },
        { "s~1t", SET("s~1t"), true },
        { "s", SET("s~1t"), false },
        { "s/t", SET("s~1t"), false },
        { "new/part", SET("new"), true }, /* it doesn't exist */
        { "new", SET("new"), true },
        { "new", SET("newer"), false },
        /* In a list, what comes or goes moves the later ones. */
        { "l/1", SET("l/10"), false },
        { "l/10", SET("l/1"), false },
        { "l/10", REMOVE("l/1"), true },
        { "l/11", SET("l/11"), true }, /* a new one at the end */
        { "l/11", SET("l/-"), true },
        { "l", SET("l/-"), true },
        { "a", SET("l/-"), false },
        { "l/5", MOVE("a", "l/2"), true },
        { "l/5", MOVE("l/2", "c"), true },
        { "l/5/x", MOVE("l/1", "l/3"), true },
        { "a", REMOVE("l/1"), false },
        /* In an object, a number is a name as any other. */
        { "o/10", REMOVE("o/1"), false },
        { "o/10", MOVE("o/1", "o/2"), false },
        { "o/2", MOVE("o/1", "o/2"), true },
        { "a", MOVE("a", "b"), true },
        { "b", MOVE("a", "b"), true },
        { "c", MOVE("a", "b"), false },
    };

    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        fill(&values, "{\"a\": 1, \"b\": 2, \"o\": {\"x\": {\"y\": 1}, \"z\": 2, \"1\": 1, \"10\": 10},"
                      " \"s/t\": 1, \"l\": [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10]}");
        Database *db = open_db("/dev/fake/values", OPEN_WRITE);
        Stream *changes = subscribe(db, cases[i].key);

        CHECK(!heard(changes));
        CHECK(make_change(db, &cases[i].change) == OK);
        CHECK(!heard(changes)); /* not before the flush */
        CHECK(db_flush(db) == OK);
        if (heard(changes) != cases[i].heard) {
            test_print(cases[i].key);
            test_print(" and the change of ");
            test_print(cases[i].change.key);
            test_print("\n");
            CHECK(false);
        }
        CHECK(!heard(changes)); /* one message */
        CHECK(stream_close(changes) == OK && db_close(db) == OK);
    }

    /* The outermost value is a list. */
    fill(&values, "[1, 2, 3]");
    Database *db = open_db("/dev/fake/values", OPEN_WRITE);
    Stream *last = subscribe(db, "2");
    CHECK(db_set_int(db, "0", 5) == OK && db_flush(db) == OK && !heard(last));
    CHECK(db_remove(db, "0") == OK && db_flush(db) == OK && heard(last));
    CHECK(stream_close(last) == OK && db_close(db) == OK);
}

static void test_wrong(void)
{
    static const char *const wrong[] = { "/", "a/", "/a", "a//b", "~", "a~", "a/~3", "~/a", "~22", "\xff" };
    Database *db = open_db("/dev/fake/values", OPEN_READ);
    Stream *stream;
    char byte;

    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        stream = (Stream *)&byte;
        CHECK(db_subscribe(db, wrong[i], &stream) == ERROR_BAD_REQUEST && !stream);
    }
    CHECK(db_subscribe(db, NULL, &stream) == ERROR_BAD_REQUEST);
    stream = subscribe(db, "~2/~0a/~1/\xc3\xa1/-");
    CHECK(stream_write(stream, "x", 1, NULL, FOREVER) == ERROR_FILE_READ_ONLY);
    CHECK(stream_move(stream, 0, FROM_START, NULL) == ERROR_NOT_SUPPORTED && stream_flush(stream, NULL) == OK);
    CHECK(stream_close(stream) == OK && db_close(db) == OK);
}

/* ---- When ---- */

static void test_flushes(void)
{
    fill(&values, "{\"a\": 1, \"b\": 1}");
    Database *db = open_db("/dev/fake/values", OPEN_WRITE);
    Database *other = open_db("/dev/fake/values", OPEN_WRITE);
    Stream *changes = subscribe(db, "a"), *all = subscribe(other, "");
    char byte = 'x';
    size_t got = 5;

    for (int i = 0; i < 3; i++)
        CHECK(db_set_int(other, "a", 1) == OK && db_flush(other) == OK); /* the same value counts */
    CHECK(stream_read(changes, &byte, 1, &got, FOREVER) == OK && got == 0 && byte == 'x');
    CHECK(!heard(changes) && heard(all));

    /* Refused, or taken back: nothing changed. */
    values.refuse = ERROR_BAD_REQUEST;
    CHECK(db_set_int(db, "a", 2) == OK && db_flush(db) == ERROR_BAD_REQUEST && !heard(changes));
    values.refuse = OK;
    db_undo(db);
    CHECK(db_flush(db) == OK && !heard(changes) && !heard(all));

    /* What was changed before the subscription, or between it and the reading. */
    CHECK(db_set_int(db, "a", 3) == OK && db_flush(db) == OK && heard(changes));
    Stream *late = subscribe(db, "a");
    CHECK(!heard(late) && int_of(other, "a") == 3);
    CHECK(db_set_int(other, "a", 4) == OK && db_flush(other) == OK);
    CHECK(int_of(db, "a") == 4 && heard(late) && heard(changes));

    /* It goes on without its Database, and hears of a db_close too. */
    CHECK(db_close(db) == OK);
    CHECK(db_set_int(other, "a", 5) == OK && db_close(other) == OK);
    CHECK(heard(changes) && heard(late) && heard(all));
    CHECK(stream_close(late) == OK);
    db = open_db("/dev/fake/values", OPEN_WRITE);
    CHECK(db_remove(db, "a") == OK && db_close(db) == OK && heard(changes) && heard(all));
    CHECK(stream_close(changes) == OK && stream_close(all) == OK);
}

static void set_volume(void *arg)
{
    change_volume(*(int *)arg);
}

static void test_by_itself(void)
{
    static int loud = 90;
    static Reader reader;

    change_volume(10); /* nobody has it open */
    Database *db = open_db("/dev/fake/volume", OPEN_READ);
    change_volume(20); /* nor subscribed */
    Stream *changes = subscribe(db, "volume"), *beside = subscribe(db, "other"), *all = subscribe(db, "");

    CHECK(!heard(changes));
    start_reading(&reader, changes);
    CHECK(thread_create("volume", set_volume, &loud, STACK, PRIORITY_NORMAL));
    CHECK(finish_reading(&reader) == OK && int_of(db, "volume") == 90);
    CHECK(!heard(changes) && !heard(beside) && heard(all));
    resolver_changed(&volume_resource, "");
    CHECK(heard(changes) && heard(beside) && heard(all));
    resolver_changed(&values.resource, ""); /* another one */
    CHECK(!heard(changes) && !heard(all));
    CHECK(stream_close(changes) == OK && stream_close(beside) == OK && stream_close(all) == OK);
    CHECK(db_close(db) == OK);
}

static void test_wait(void)
{
    Database *db = open_db("/dev/fake/volume", OPEN_READ);
    Stream *file;

    put_file("/tmp/ready", "x");
    CHECK(stream_open("/tmp/ready", OPEN_READ, &file, 0) == OK);
    StreamWait waits[] = { { subscribe(db, "volume"), WAIT_READ, true },
                           { subscribe(db, "other"), WAIT_READ, true },
                           { file, WAIT_READ, false } };

    CHECK(stream_wait(waits, 2, 20) == ERROR_TIME_LIMIT && !waits[0].ready && !waits[1].ready);
    change_volume(1);
    CHECK(stream_wait(waits, 3, FOREVER) == OK);
    CHECK(waits[0].ready && !waits[1].ready && waits[2].ready);
    CHECK(stream_wait(waits, 2, FOREVER) == OK && waits[0].ready); /* it took nothing */
    CHECK(heard(waits[0].stream) && stream_wait(waits, 2, 0) == ERROR_TIME_LIMIT);
    CHECK(stream_read(waits[0].stream, NULL, 0, NULL, 20) == ERROR_TIME_LIMIT);
    for (int i = 0; i < 3; i++)
        CHECK(stream_close(waits[i].stream) == OK);
    CHECK(db_close(db) == OK);
    remove_file("ready");
}

/* ---- Files and folders ---- */

static void test_file(void)
{
    put_file("/tmp/a.toml", "a = 1\nb = 1\n");
    Database *db = open_db("/tmp/a.toml", OPEN_WRITE), *tmp = open_db("/tmp", OPEN_WRITE);
    Database *other = open_db("/tmp/../tmp//a.toml", OPEN_WRITE);
    Stream *a = subscribe(db, "a"), *b = subscribe(db, "b");

    CHECK(db_set_int(other, "a", 2) == OK && !heard(a));
    CHECK(db_flush(other) == OK && heard(a) && !heard(b));

    /* It is the same one with another name, also without the first Database. */
    CHECK(db_move(tmp, "a.toml", tmp, "b.toml", false) == OK && db_flush(tmp) == OK);
    CHECK(!heard(a) && db_close(db) == OK && db_close(other) == OK);
    db = open_db("/tmp/b.toml", OPEN_WRITE);
    CHECK(db_set_int(db, "b", 3) == OK && db_flush(db) == OK && !heard(a) && heard(b));

    /* A save that can't be made. */
    CHECK(db_move(tmp, "b.toml", tmp, "b.json", false) == OK && db_flush(tmp) == OK);
    CHECK(db_set_null(db, "a") == OK);
    CHECK(db_move(tmp, "b.json", tmp, "b.toml", false) == OK && db_flush(tmp) == OK);
    CHECK(db_flush(db) == ERROR_NOT_SUPPORTED && !heard(a));
    db_undo(db);

    /* Emptied: all of it. */
    other = open_db("/tmp/b.toml", OPEN_WRITE | OPEN_EMPTY);
    CHECK(!heard(a) && db_close(other) == OK && heard(a) && heard(b));
    CHECK(db_close(db) == OK && stream_close(a) == OK && stream_close(b) == OK && db_close(tmp) == OK);
    remove_file("b.toml");
}

static void create_folder(Database *tmp, const char *name)
{
    char key[32];

    snprintf(key, sizeof key, "%s/type", name);
    CHECK(db_set_empty(tmp, name, DB_OBJECT) == OK && db_set_text(tmp, key, "folder") == OK);
}

static void test_folders(void)
{
    Database *tmp = open_db("/tmp", OPEN_WRITE);

    create_folder(tmp, "from");
    create_folder(tmp, "to");
    CHECK(db_flush(tmp) == OK);
    put_file("/tmp/from/1", "x");
    put_file("/tmp/from/2", "x");
    Database *from = open_db("/tmp/from", OPEN_WRITE), *to = open_db("/tmp/to", OPEN_WRITE);
    Stream *left = subscribe(from, "1"), *beside = subscribe(from, "2"), *came = subscribe(to, "new");
    Stream *all = subscribe(to, ""), *above = subscribe(tmp, "");

    CHECK(db_move(from, "1", to, "new", false) == OK && !heard(left) && !heard(came));
    CHECK(db_flush(from) == OK && heard(left) && heard(came) && heard(all) && !heard(beside));
    CHECK(!heard(above)); /* a folder tells only of what is directly in it */
    CHECK(db_move(to, "new", to, "newer", false) == OK && db_flush(to) == OK && heard(came) && heard(all));
    CHECK(db_set_bool(from, "2/executable", true) == OK && db_flush(from) == OK && heard(beside));
    CHECK(stream_close(left) == OK && stream_close(beside) == OK && stream_close(came) == OK);
    CHECK(stream_close(all) == OK && stream_close(above) == OK);
    CHECK(db_remove(from, "2") == OK && db_close(from) == OK);
    CHECK(db_remove(to, "newer") == OK && db_close(to) == OK);
    CHECK(db_remove(tmp, "from") == OK && db_remove(tmp, "to") == OK && db_close(tmp) == OK);
}

/* ---- What a folder tells of its files, in /tmp and in a card ---- */

static const char *place; /* "/tmp" or "/sd" */

static const char *path_of(const char *name)
{
    static char path[64];

    snprintf(path, sizeof path, "%s/%s", place, name);
    return path;
}

static Stream *open_in(const char *name, unsigned how)
{
    Stream *stream = NULL;

    CHECK(stream_open(path_of(name), how, &stream, 0) == OK && stream);
    if (!stream)
        test_end();
    return stream;
}

static void write_text(Stream *stream, const char *text)
{
    CHECK(stream_write(stream, text, strlen(text), NULL, 0) == OK);
}

static void make_folders(const char *one, const char *other)
{
    Database *top = open_db(place, OPEN_WRITE);

    create_folder(top, one);
    if (other)
        create_folder(top, other);
    CHECK(db_close(top) == OK);
}

static void test_created_and_closed(void)
{
    make_folders("box", "beside");
    Database *top = open_db(place, OPEN_WRITE), *box = open_db(path_of("box"), OPEN_WRITE);
    Database *beside = open_db(path_of("beside"), OPEN_READ);
    Stream *all = subscribe(box, ""), *song = subscribe(box, "song.mp3");
    Stream *size = subscribe(box, "song.mp3/size"), *second = subscribe(box, "song.mp");
    Stream *above = subscribe(top, ""), *others = subscribe(beside, ""), *one, *two;
    Block *block;

    /* Created: at once, and nothing at the close, since nothing was written. */
    one = open_in("box/song.mp3", OPEN_WRITE | OPEN_CREATE);
    CHECK(heard(all) && heard(song) && heard(size));
    CHECK(stream_close(one) == OK && !heard(all) && !heard(song));
    CHECK(stream_close(open_in("box/song.mp3", OPEN_WRITE | OPEN_CREATE)) == OK && !heard(all));
    CHECK(stream_close(open_in("box/song.mp3", OPEN_READ)) == OK && !heard(all));
    CHECK(stream_open(path_of("box/song.mp3"), OPEN_WRITE | OPEN_NEW, &one, 0) == ERROR_FILE_EXISTS);
    CHECK(stream_open(path_of("box/none"), OPEN_WRITE, &one, 0) == ERROR_FILE_NOT_FOUND && !heard(all));

    /* Written: only when the last one closes it. */
    one = open_in("box/song.mp3", OPEN_WRITE);
    two = open_in("box/song.mp3", OPEN_WRITE);
    write_text(one, "12345");
    CHECK(stream_flush(one, NULL) == OK);
    if (strcmp(place, "/sd") == 0)
        thread_sleep(1500); /* fs saves it by itself */
    write_text(two, "1234567");
    CHECK(!heard(all) && stream_close(one) == OK && !heard(all));
    CHECK(stream_close(two) == OK && heard(all) && heard(song) && heard(size) && !heard(all));
    CHECK(int_of(box, "song.mp3/size") == 7);
    CHECK(stream_close(open_in("box/song.mp3", OPEN_READ)) == OK && !heard(all)); /* it isn't remembered */

    /* Another size, and emptied. */
    CHECK(block_open(path_of("box/song.mp3"), OPEN_WRITE, &block) == OK);
    CHECK(block_resize(block, 3) == OK && !heard(all) && block_close(block) == OK && heard(all));
    CHECK(int_of(box, "song.mp3/size") == 3);
    one = open_in("box/song.mp3", OPEN_WRITE | OPEN_EMPTY);
    CHECK(!heard(all) && stream_close(one) == OK && heard(all) && int_of(box, "song.mp3/size") == 0);
    two = open_in("box/song.mp3", OPEN_READ);
    CHECK(stream_close(open_in("box/song.mp3", OPEN_WRITE | OPEN_EMPTY)) == OK && !heard(all));
    CHECK(stream_close(two) == OK && heard(all) && heard(song) && heard(size));

    CHECK(!heard(second) && !heard(above) && !heard(others));
    stream_close(open_in("in the main folder", OPEN_WRITE | OPEN_NEW));
    CHECK(heard(above) && !heard(all) && !heard(others));

    CHECK(stream_close(all) == OK && stream_close(song) == OK && stream_close(size) == OK);
    CHECK(stream_close(second) == OK && stream_close(above) == OK && stream_close(others) == OK);
    CHECK(db_remove(box, "song.mp3") == OK && db_close(box) == OK && db_close(beside) == OK);
    CHECK(db_remove(top, "in the main folder") == OK && db_remove(top, "box") == OK);
    CHECK(db_remove(top, "beside") == OK && db_close(top) == OK);
}

/* The file, or its folder, isn't where it was when it was opened. */
static void test_moved_and_removed(void)
{
    make_folders("from", "to");
    Database *top = open_db(place, OPEN_WRITE), *from = open_db(path_of("from"), OPEN_WRITE);
    Database *to = open_db(path_of("to"), OPEN_WRITE);
    Stream *left = subscribe(from, ""), *came = subscribe(to, "b~0c"), *file;

    file = open_in("from/a", OPEN_WRITE | OPEN_NEW);
    CHECK(heard(left));
    write_text(file, "123");
    CHECK(db_move(from, "a", to, "b~0c", false) == OK && db_flush(from) == OK && heard(left) && heard(came));
    CHECK(stream_close(file) == OK && heard(came) && !heard(left));

    /* A folder with another name. */
    CHECK(db_move(top, "to", top, "too", false) == OK && db_flush(top) == OK && !heard(came));
    file = open_in("too/b~c", OPEN_WRITE);
    write_text(file, "12345");
    CHECK(stream_close(file) == OK && heard(came) && int_of(to, "b~0c/size") == 5);

    /* Removed: only that. */
    file = open_in("too/b~c", OPEN_WRITE);
    write_text(file, "1");
    CHECK(db_remove(to, "b~0c") == OK && db_flush(to) == OK && heard(came));
    CHECK(stream_close(file) == OK && !heard(came));
    file = open_in("from/a", OPEN_WRITE | OPEN_NEW);
    write_text(file, "1");
    CHECK(db_remove(from, "a") == OK && db_flush(from) == OK && heard(left));
    stream_close(open_in("from/a", OPEN_WRITE | OPEN_NEW)); /* another one with its name */
    CHECK(heard(left) && stream_close(file) == OK && !heard(left));

    CHECK(stream_close(left) == OK && stream_close(came) == OK && db_remove(from, "a") == OK);
    CHECK(db_close(from) == OK && db_close(to) == OK);
    CHECK(db_remove(top, "from") == OK && db_remove(top, "too") == OK && db_close(top) == OK);
}

/* A file that is saved as a database, by `replace`. */
static void test_saved_database(void)
{
    make_folders("box", NULL);
    stream_close(open_in("box/a.toml", OPEN_WRITE | OPEN_NEW));
    Database *box = open_db(path_of("box"), OPEN_WRITE);
    Database *db = open_db(path_of("box/a.toml"), OPEN_WRITE);
    Stream *all = subscribe(box, "");

    CHECK(db_set_int(db, "a", 1) == OK && db_flush(db) == OK && !heard(all));
    CHECK(db_close(db) == OK && heard(all) && int_of(box, "a.toml/size") > 0);
    db = open_db(path_of("box/a.toml"), OPEN_WRITE);
    CHECK(db_close(db) == OK && !heard(all));
    CHECK(stream_close(all) == OK && db_remove(box, "a.toml") == OK && db_close(box) == OK);
    box = open_db(place, OPEN_WRITE);
    CHECK(db_remove(box, "box") == OK && db_close(box) == OK);
}

/* On a card, one file and one folder have many names. The key is the one that the card has. */
static void test_capitals(void)
{
    make_folders("Box", NULL);
    Database *box = open_db(path_of("bOX"), OPEN_WRITE);
    Stream *changes = subscribe(box, "Song.mp3"), *file;

    file = open_in("BOX/Song.mp3", OPEN_WRITE | OPEN_NEW);
    CHECK(heard(changes));
    CHECK(stream_close(file) == OK && !heard(changes));
    file = open_in("box/SONG.MP3", OPEN_WRITE);
    write_text(file, "1");
    CHECK(stream_close(file) == OK && heard(changes));
    CHECK(stream_close(changes) == OK && db_remove(box, "Song.mp3") == OK && db_close(box) == OK);
    box = open_db(place, OPEN_WRITE);
    CHECK(db_remove(box, "Box") == OK && db_close(box) == OK);
}

/* For the log only. */
static unsigned create_many(unsigned count)
{
    char name[24];
    uint64_t start = time_now_us();

    for (unsigned i = 0; i < count; i++) {
        snprintf(name, sizeof name, "many/F%u", i);
        stream_close(open_in(name, OPEN_WRITE | OPEN_NEW));
    }
    unsigned ms = (unsigned)((time_now_us() - start) / 1000);
    Database *many = open_db(path_of("many"), OPEN_WRITE);
    for (unsigned i = 0; i < count; i++) {
        snprintf(name, sizeof name, "F%u", i);
        CHECK(db_remove(many, name) == OK && db_flush(many) == OK);
    }
    CHECK(db_close(many) == OK);
    return ms;
}

static void measure_creating(void)
{
    /* On a card each one is looked for among all the others, so 1,000 take the Nano too long. */
    unsigned files = strcmp(place, "/sd") == 0 ? 100 : 1000;

    make_folders("many", NULL);
    unsigned alone = create_many(files);
    Database *many = open_db(path_of("many"), OPEN_READ);
    Stream *changes = subscribe(many, "");
    unsigned told = create_many(files);

    CHECK(heard(changes) && stream_close(changes) == OK && db_close(many) == OK);
    log_info("test", "%s: %u files created in %u ms, and in %u ms with a subscription", place, files,
             alone, told);
    Database *top = open_db(place, OPEN_WRITE);
    CHECK(db_remove(top, "many") == OK && db_close(top) == OK);
}

static void test_folder_tells(const char *where)
{
    place = where;
    test_created_and_closed();
    test_moved_and_removed();
    test_saved_database();
    if (strcmp(where, "/sd") == 0)
        test_capitals();
    measure_creating();
}

/* A file that was written, and its folder, when the card goes away. */
static void test_card_gone(void)
{
    Database *top = open_db("/sd", OPEN_READ);
    Stream *changes = subscribe(top, ""), *file = open_in("gone", OPEN_WRITE | OPEN_CREATE);

    CHECK(heard(changes));
    write_text(file, "1");
    take_out(&cards[0]);
    WAIT_SOON(stream_read(changes, NULL, 0, NULL, 0) == ERROR_GONE);
    CHECK(stream_close(file) == OK && stream_read(changes, NULL, 0, NULL, 0) == ERROR_GONE);
    CHECK(stream_close(changes) == OK && db_close(top) == OK);
}

/* From one database to another: two updates. */
static void test_moves(void)
{
    fill(&values, "{\"a\": {\"b\": 1}, \"c\": 2}");
    put_file("/tmp/to.toml", "list = [1]\n");
    Database *from = open_db("/dev/fake/values", OPEN_WRITE), *to = open_db("/tmp/to.toml", OPEN_WRITE);
    Stream *left = subscribe(from, "a/b"), *came = subscribe(to, "x/b");
    Stream *first = subscribe(to, "list/0"), *new = subscribe(to, "list/1");

    /* The second half is refused: only the other one changed. */
    values.refuse = ERROR_BAD_REQUEST;
    CHECK(db_move(from, "a", to, "x", false) == OK && db_flush(from) == ERROR_BAD_REQUEST);
    CHECK(!heard(left) && heard(came));
    values.refuse = OK;
    CHECK(db_flush(from) == OK && heard(left) && !heard(came)); /* it isn't sent again */

    CHECK(db_move(from, "c", to, "list/-", false) == OK && db_flush(from) == OK);
    CHECK(heard(new) && !heard(first) && !heard(came) && !heard(left));
    CHECK(stream_close(left) == OK && stream_close(came) == OK);
    CHECK(stream_close(first) == OK && stream_close(new) == OK);
    CHECK(db_close(from) == OK && db_close(to) == OK);
    remove_file("to.toml");
}

/* ---- The end ---- */

static void test_closed(void)
{
    static Reader reader;
    Database *db = open_db("/dev/fake/volume", OPEN_READ);
    Stream *changes = subscribe(db, "volume");

    start_reading(&reader, changes);
    CHECK(stream_close(changes) == OK && finish_reading(&reader) == ERROR_GONE);
    CHECK(db_close(db) == OK);
}

static Place *test_device_gone(Place *place)
{
    static Reader reader;
    Database *db = open_db("/dev/fake/volume", OPEN_READ);
    Stream *waited = subscribe(db, "volume"), *kept = subscribe(db, ""), *stream;

    start_reading(&reader, waited);
    change_volume(2);
    CHECK(finish_reading(&reader) == OK);
    start_reading(&reader, waited);
    resolver_remove(place);
    CHECK(finish_reading(&reader) == ERROR_GONE);
    CHECK(stream_read(kept, NULL, 0, NULL, FOREVER) == ERROR_GONE); /* also with a message in it */
    CHECK(db_subscribe(db, "volume", &stream) == ERROR_GONE && !stream);
    change_volume(3);
    place = resolver_add("fake", open_fake, NULL);
    change_volume(4);
    CHECK(stream_read(kept, NULL, 0, NULL, 0) == ERROR_GONE);
    CHECK(stream_close(waited) == OK && db_close(db) == OK && stream_close(kept) == OK);
    return place;
}

/* ---- Many threads ---- */

#define THREADS 4
#define ROUNDS 200

static atomic_int ended;

static void set_key(void *arg)
{
    const char *key = arg;
    Database *db = open_db("/dev/fake/values", OPEN_WRITE);

    for (int i = 1; i <= ROUNDS; i++)
        CHECK(db_set_int(db, key, i) == OK && db_flush(db) == OK);
    CHECK(db_close(db) == OK);
    atomic_fetch_add(&ended, 1);
}

/* Until it sees the last value. A lost message would leave it here for ever. */
static void follow_key(void *arg)
{
    const char *key = arg;
    Database *db = open_db("/dev/fake/values", OPEN_READ);
    Stream *changes = subscribe(db, key);

    while (int_of(db, key) != ROUNDS)
        CHECK(stream_read(changes, NULL, 0, NULL, FOREVER) == OK);
    CHECK(stream_close(changes) == OK && db_close(db) == OK);
    atomic_fetch_add(&ended, 1);
}

static void test_threads(void)
{
    static char keys[THREADS][2] = { "a", "b", "c", "d" };

    fill(&values, "{\"a\": 0, \"b\": 0, \"c\": 0, \"d\": 0}");
    atomic_store(&ended, 0);
    for (int i = 0; i < THREADS; i++) {
        CHECK(thread_create("follow", follow_key, keys[i], STACK, PRIORITY_NORMAL));
        CHECK(thread_create("set", set_key, keys[i], STACK, PRIORITY_NORMAL));
    }
    WAIT_SOON(atomic_load(&ended) == 2 * THREADS);
    CHECK(atomic_load(&ended) == 2 * THREADS);
    if (atomic_load(&ended) != 2 * THREADS)
        test_end();
}

/* A device that goes away while others subscribe to it and end that. */
static atomic_bool removing_ends;

static void subscribe_always(void *arg)
{
    Database *db;
    Stream *stream;

    (void)arg;
    while (!atomic_load(&removing_ends)) {
        if (db_open("/dev/fake/volume", OPEN_READ, &db, NULL, 0) != OK)
            continue;
        Error e = db_subscribe(db, "volume", &stream);
        CHECK(e == OK || e == ERROR_GONE);
        if (e == OK) {
            e = stream_read(stream, NULL, 0, NULL, 0);
            CHECK(e == OK || e == ERROR_TIME_LIMIT || e == ERROR_GONE);
            CHECK(stream_close(stream) == OK);
        }
        db_abandon(db);
    }
    atomic_fetch_add(&ended, 1);
}

static Place *test_removing(Place *place)
{
    atomic_store(&ended, 0);
    for (int i = 0; i < THREADS; i++)
        CHECK(thread_create("subscribe", subscribe_always, NULL, STACK, PRIORITY_NORMAL));
    for (int i = 0; i < 50; i++) {
        change_volume(i);
        thread_sleep(1);
        resolver_remove(place);
        place = resolver_add("fake", open_fake, NULL);
        CHECK(place);
    }
    atomic_store(&removing_ends, true);
    WAIT_SOON(atomic_load(&ended) == THREADS);
    CHECK(atomic_load(&ended) == THREADS);
    return place;
}

static void test_leaks(void)
{
    size_t before = 0;

    put_file("/tmp/leaks", "a = 1\n");
    for (int i = 0; i <= 100; i++) {
        Database *db = open_db(i % 4 < 2 ? "/tmp/leaks" : "/dev/fake/volume", OPEN_READ);
        Stream *stream = subscribe(db, "a");

        if (i % 2) {
            CHECK(db_close(db) == OK && stream_close(stream) == OK);
        } else {
            CHECK(stream_close(stream) == OK && db_close(db) == OK);
        }
        CHECK(db_open("/tmp/leaks", OPEN_READ, &db, NULL, 0) == OK);
        CHECK(db_subscribe(db, "a//b", &stream) == ERROR_BAD_REQUEST && db_close(db) == OK);
        if (i == 0) /* the first may leave something for the next ones */
            before = mem_free_size();
    }
    CHECK(mem_free_size() + 1024 > before);
    remove_file("leaks");
}

void kernel_main(void)
{
    lock_init(&volume_lock);
    make_card(&cards[0], 4000, 1); /* 2 MB */
    resolver_init();
    fs_init();
    ramdisk_init();
    Place *place = resolver_add("fake", open_fake, NULL);
    waits_set_stopped(count_sleep);
    test_keys();
    test_wrong();
    test_flushes();
    test_by_itself();
    test_wait();
    test_file();
    test_folders();
    test_folder_tells("/tmp");
    drivers_start(drivers);
    fs_start();
    put_in(&cards[0]);
    WAIT_SOON(fs_next(NULL));
    test_folder_tells("/sd");
    test_card_gone();
    test_moves();
    test_closed();
    test_threads();
    place = test_device_gone(place);
    test_removing(place);
    thread_sleep(100); /* the stacks of the last threads are freed */
    test_leaks();
    waits_set_stopped(NULL);
    drivers_stop();
    test_end();
}
