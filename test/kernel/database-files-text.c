/* One file as text, as a database and mapped at once: who may open what, and what a save of each keeps of
 * the others. In /tmp and in a card in memory. */
#include "database-values.h"

#include "block.h"
#include "log.h"
#include "memory-cards.h"
#include "ramdisk.h"
#include "stream.h"

#include "card-files.h"

#define STACK 16384
#define MB (1024 * 1024)

static const char *folder; /* where the files of a test are: "/tmp" or "/sd" */

/* ---- Help ---- */

/* The last four are good. Not for several threads. */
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

static Block *open_block(const char *path, unsigned how)
{
    Block *block = NULL;

    CHECK(block_open(path, how, &block) == OK && block);
    if (!block)
        test_end();
    return block;
}

static Block *open_text(const char *name, unsigned how)
{
    return open_block(path_of(name), how);
}

/* All the text becomes this one. */
static void write_all(Block *block, const char *text)
{
    CHECK(block_resize(block, 0) == OK && block_write(block, 0, text, strlen(text), NULL) == OK);
}

static void put_file(const char *name, const char *text)
{
    Block *block = open_text(name, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY);

    CHECK(block_write(block, 0, text, strlen(text), NULL) == OK && block_close(block) == OK);
}

/* All the text that this one has. */
static bool reads(Block *block, const char *text)
{
    char got[512];
    size_t size = 0;

    CHECK(block_read(block, 0, got, sizeof got - 1, &size) == OK);
    got[size] = '\0';
    bool same = strcmp(got, text) == 0;
    if (!same) {
        test_print("found: ");
        test_print(got);
        test_print("\n");
    }
    return same;
}

/* What is in the file, as somebody who opens it only to read gets it. */
static bool file_is(const char *name, const char *text)
{
    Block *block = open_text(name, OPEN_READ);
    bool same = reads(block, text);

    CHECK(block_close(block) == OK);
    return same;
}

static Error flush_at(Block *block, int expected_line)
{
    int line = 77;
    Error e = block_flush(block, &line);

    CHECK(line == expected_line);
    return e;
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

static Error db_error(const char *name)
{
    Database *db = NULL;
    Error e = db_open(path_of(name), OPEN_READ, &db, NULL, 0);

    CHECK((e == OK) == (db != NULL));
    if (db)
        db_abandon(db);
    return e;
}

static Error map_error(const char *name)
{
    Block *block = open_text(name, OPEN_READ);
    void *memory;
    Error e = block_map(block, &memory);

    CHECK((e == OK) == (memory != NULL) && block_close(block) == OK);
    return e;
}

/* Is there a message? It is taken. */
static bool heard(Stream *changes)
{
    return stream_read(changes, NULL, 0, NULL, 0) == OK;
}

/* ---- Who may open what ---- */

typedef enum { READER, WRITER, STREAM_WRITER, DATABASE, MAPPED, WAYS } Way;

typedef struct {
    Way way;
    Block *block;
    Stream *stream;
    Database *db;
} Opened;

static Error open_way(Opened *o, Way way, const char *path)
{
    void *memory;
    Error e;

    *o = (Opened){ .way = way };
    if (way == DATABASE)
        return db_open(path, OPEN_WRITE, &o->db, NULL, 0);
    if (way == STREAM_WRITER)
        return stream_open(path, OPEN_WRITE, &o->stream, 0);
    e = block_open(path, way == WRITER ? OPEN_WRITE : OPEN_READ, &o->block);
    if (e != OK || way != MAPPED)
        return e;
    e = block_map(o->block, &memory);
    if (e != OK)
        CHECK(block_close(o->block) == OK);
    return e;
}

static void close_way(Opened *o)
{
    if (o->db)
        CHECK(db_close(o->db) == OK);
    else if (o->stream)
        CHECK(stream_close(o->stream) == OK);
    else
        CHECK(block_close(o->block) == OK);
}

/* The second one is opened by a link. */
static void test_table(void)
{
    static const Error expected[WAYS][WAYS] = {
        /* first, then: READER, WRITER, STREAM_WRITER, DATABASE, MAPPED */
        [WRITER] = { OK, OK, OK, ERROR_FILE_BEING_WRITTEN, OK },
        [STREAM_WRITER] = { OK, OK, OK, ERROR_FILE_BEING_WRITTEN, OK },
        [DATABASE] = { OK, OK, OK, OK, ERROR_FILE_OPEN },
        [MAPPED] = { OK, OK, OK, ERROR_FILE_OPEN, OK },
    };
    Database *files = open_db(folder, OPEN_WRITE);

    put_file("table", "a = 1\n");
    CHECK(db_set_empty(files, "link", DB_OBJECT) == OK && db_set_text(files, "link/type", "link") == OK);
    CHECK(db_set_text(files, "link/to", "table") == OK && db_close(files) == OK);
    for (int first = 0; first < WAYS; first++)
        for (int second = 0; second < WAYS; second++)
            for (int order = 0; order < 2; order++) {
                Opened one, other;
                CHECK(open_way(&one, first, path_of("table")) == OK);
                Error e = open_way(&other, second, path_of("link"));
                if (e != expected[first][second])
                    log_info("test", "%d and then %d: %s", first, second, error_text(e));
                CHECK(e == expected[first][second]);
                if (e == OK) {
                    close_way(order ? &one : &other);
                    close_way(order ? &other : &one);
                    continue;
                }
                close_way(&one);
                CHECK(open_way(&other, second, path_of("link")) == OK); /* now it works */
                close_way(&other);
            }

    /* Mapped and being written: what is said is that somebody writes. */
    Opened mapped, writer;
    CHECK(open_way(&mapped, MAPPED, path_of("table")) == OK && open_way(&writer, WRITER, path_of("table")) == OK);
    CHECK(db_error("table") == ERROR_FILE_BEING_WRITTEN);
    close_way(&writer);
    CHECK(db_error("table") == ERROR_FILE_OPEN);
    close_way(&mapped);
    CHECK(db_error("table") == OK && file_is("table", "a = 1\n"));
    remove_file("link");
    remove_file("table");
}

/* What was refused leaves nothing behind. */
static void test_refused_opens(void)
{
    Block *block, *none;
    Database *db;
    Stream *stream;

    put_file("refused", "a = \n");
    CHECK(db_error("refused") == ERROR_BAD_TEXT && map_error("refused") == OK);
    block = open_text("refused", OPEN_WRITE); /* not a draft: it may write anything */
    write_all(block, "b = \n");
    CHECK(block_close(block) == OK && file_is("refused", "b = \n"));
    CHECK(block_open(path_of("refused"), OPEN_EMPTY, &none) == ERROR_BAD_REQUEST && !none);
    CHECK(stream_open(path_of("refused"), OPEN_EMPTY, &stream, 0) == ERROR_BAD_REQUEST && !stream);
    CHECK(file_is("refused", "b = \n"));

    /* A mapped file can't be emptied, and who tried isn't a writer. */
    put_file("refused", "a = 1\n");
    block = open_text("refused", OPEN_READ);
    CHECK(block_map(block, &(void *){ NULL }) == OK);
    CHECK(block_open(path_of("refused"), OPEN_WRITE | OPEN_EMPTY, &none) == ERROR_BLOCK_MAPPED && !none);
    CHECK(db_error("refused") == ERROR_FILE_OPEN && block_close(block) == OK && db_error("refused") == OK);

    /* The draft is a user of the database, also after the other one closed. */
    db = open_file("refused", OPEN_READ);
    block = open_text("refused", OPEN_WRITE);
    CHECK(block_map(block, &(void *){ NULL }) == ERROR_FILE_OPEN);
    CHECK(db_close(db) == OK && db_error("refused") == OK && map_error("refused") == ERROR_FILE_OPEN);
    write_all(block, "a = 2\n");
    db = open_file("refused", OPEN_READ);
    CHECK(int_of(db, "a") == 1 && block_close(block) == OK && int_of(db, "a") == 2);
    CHECK(db_close(db) == OK && map_error("refused") == OK && file_is("refused", "a = 2\n"));
    remove_file("refused");
}

/* ---- Saving a draft ---- */

static void test_exact_text(void)
{
    static const char odd[] = "# First\n\n\nb   =  2   # two\nborn = 1979-05-27\n[ p ]\nx=[1,\n 2]\n# last";
    static const char spaces[] = "b=2 # two\n\n# First\nborn = 1979-05-27\n[p]\nx = [1, 2]\n# last";
    Database *db;
    Block *block;

    put_file("exact", "a = 1\nb = 1\n");
    db = open_file("exact", OPEN_WRITE);
    CHECK(int_of(db, "a") == 1);
    block = open_text("exact", OPEN_WRITE);
    CHECK(reads(block, "a = 1\nb = 1\n"));
    write_all(block, odd);
    CHECK(int_of(db, "b") == 1 && file_is("exact", "a = 1\nb = 1\n"));
    CHECK(flush_at(block, 0) == OK && file_is("exact", odd));
    CHECK(int_of(db, "b") == 2 && int_of(db, "p/x/1") == 2 && text_is(db, "born", "1979-05-27"));
    CHECK(type_error(db, "a") == ERROR_NOT_FOUND && comment_is(db, "b", "First\ntwo"));

    /* Only the spaces, and the order. */
    write_all(block, spaces);
    CHECK(block_close(block) == OK && file_is("exact", spaces) && int_of(db, "b") == 2);
    CHECK(db_set_int(db, "b", 3) == OK && db_close(db) == OK);
    CHECK(file_is("exact", "# two\nb = 3\n# First\nborn = \"1979-05-27\"\n\n[p]\nx = [1, 2]\n# last\n"));
    remove_file("exact");
}

static void test_not_written(void)
{
    char before[64], after[64];
    Database *files = open_db(folder, OPEN_READ), *db;
    Block *block;

    put_file("same", "a  =  1");
    CHECK(db_get_text(files, "same/date", before, sizeof before, NULL) == OK);
    thread_sleep(5);
    db = open_file("same", OPEN_WRITE);
    block = open_text("same", OPEN_WRITE);
    CHECK(block_flush(block, NULL) == OK);
    write_all(block, "a  =  1");
    CHECK(block_close(block) == OK && db_close(db) == OK);
    CHECK(db_get_text(files, "same/date", after, sizeof after, NULL) == OK && strcmp(before, after) == 0);
    CHECK(db_close(files) == OK && file_is("same", "a  =  1"));
    remove_file("same");
}

static void test_both_change(void)
{
    Database *db;
    Block *block;

    put_file("both", "a = 1\nb = 1\nc = 1\n");
    db = open_file("both", OPEN_WRITE);
    block = open_text("both", OPEN_WRITE);
    CHECK(db_set_int(db, "a", 2) == OK && db_set_int(db, "c", 2) == OK && db_flush(db) == OK);
    write_all(block, "a = 1\nb = 3\nc = 3\n");
    CHECK(reads(block, "a = 1\nb = 3\nc = 3\n") && flush_at(block, 0) == OK);
    CHECK(file_is("both", "a = 2\nb = 3\nc = 3\n") && int_of(db, "a") == 2 && int_of(db, "c") == 3);

    /* The draft still says a = 1, which is no edit. */
    write_all(block, "a = 1\nb = 4\nc = 3\n");
    CHECK(flush_at(block, 0) == OK && file_is("both", "a = 2\nb = 4\nc = 3\n"));

    /* Not flushed when the text is saved. */
    CHECK(block_close(block) == OK && db_set_int(db, "a", 5) == OK);
    block = open_text("both", OPEN_WRITE);
    write_all(block, "a = 2\nb = 6\nc = 3\n");
    CHECK(block_close(block) == OK && int_of(db, "a") == 5 && file_is("both", "a = 2\nb = 6\nc = 3\n"));
    CHECK(db_flush(db) == OK && file_is("both", "a = 5\nb = 6\nc = 3\n"));

    /* An edit of what isn't there any more: the draft stays. */
    CHECK(db_set_empty(db, "o", DB_OBJECT) == OK && db_set_int(db, "o/x", 1) == OK && db_flush(db) == OK);
    block = open_text("both", OPEN_WRITE);
    CHECK(db_remove(db, "o") == OK && db_flush(db) == OK);
    write_all(block, "a = 5\nb = 6\nc = 3\n\n[o]\nx = 2\n");
    CHECK(flush_at(block, 0) == ERROR_NOT_FOUND && type_error(db, "o") == ERROR_NOT_FOUND);
    write_all(block, "a = 7\nb = 6\nc = 3\n\n[o]\nx = 1\n");
    CHECK(block_close(block) == OK && int_of(db, "a") == 7 && type_error(db, "o") == ERROR_NOT_FOUND);
    CHECK(db_close(db) == OK && file_is("both", "a = 7\nb = 6\nc = 3\n"));
    remove_file("both");
}

/* Two drafts, and the second is saved after the first. */
static void test_two_drafts(void)
{
    Database *db;
    Block *one, *two;

    put_file("two", "a = 1\nb = 1\n");
    db = open_file("two", OPEN_READ);
    one = open_text("two", OPEN_WRITE);
    two = open_text("two", OPEN_WRITE);
    CHECK(db_close(db) == OK);
    write_all(one, "a = 2\nb = 1\n");
    write_all(two, "a = 1\nb = 2\n");
    CHECK(reads(one, "a = 2\nb = 1\n") && block_close(one) == OK && file_is("two", "a = 2\nb = 1\n"));
    CHECK(block_close(two) == OK && file_is("two", "a = 2\nb = 2\n") && map_error("two") == OK);
    remove_file("two");
}

static void test_broken(void)
{
    Database *db;
    Block *block;

    put_file("broken", "a = 1\nb = 1\n");
    db = open_file("broken", OPEN_READ);
    block = open_text("broken", OPEN_WRITE);
    write_all(block, "a = 2\nb = \n");
    CHECK(flush_at(block, 2) == ERROR_BAD_TEXT && file_is("broken", "a = 1\nb = 1\n") && int_of(db, "a") == 1);
    write_all(block, "a = 2\nb = 4\n");
    CHECK(flush_at(block, 0) == OK && file_is("broken", "a = 2\nb = 4\n") && int_of(db, "b") == 4);
    write_all(block, "= 5\n");
    CHECK(block_close(block) == ERROR_BAD_TEXT && file_is("broken", "a = 2\nb = 4\n") && int_of(db, "b") == 4);

    block = open_text("broken", OPEN_WRITE);
    write_all(block, "a = 9\n");
    CHECK(block_abandon(block) == OK && file_is("broken", "a = 2\nb = 4\n") && int_of(db, "a") == 2);
    CHECK(db_close(db) == OK && db_error("broken") == OK);
    remove_file("broken");
}

static void test_emptying(void)
{
    Database *db;
    Block *block;
    Stream *stream;

    put_file("empty", "a = 1\n");
    db = open_file("empty", OPEN_READ);
    block = open_text("empty", OPEN_WRITE | OPEN_EMPTY);
    CHECK(reads(block, "") && file_is("empty", "a = 1\n") && int_of(db, "a") == 1);
    CHECK(block_write(block, 0, "b = 2\n", 6, NULL) == OK && file_is("empty", "a = 1\n"));
    CHECK(block_close(block) == OK && file_is("empty", "b = 2\n"));
    CHECK(int_of(db, "b") == 2 && type_error(db, "a") == ERROR_NOT_FOUND);

    CHECK(stream_open(path_of("empty"), OPEN_WRITE | OPEN_END, &stream, 0) == OK);
    CHECK(stream_write(stream, "c = 3\n", 6, NULL, 0) == OK && file_is("empty", "b = 2\n"));
    CHECK(stream_close(stream) == OK && file_is("empty", "b = 2\nc = 3\n") && int_of(db, "c") == 3);

    /* Nothing written: it is emptied all the same. */
    CHECK(stream_open(path_of("empty"), OPEN_WRITE | OPEN_EMPTY, &stream, 0) == OK);
    CHECK(file_is("empty", "b = 2\nc = 3\n") && stream_close(stream) == OK && file_is("empty", ""));
    CHECK(type_error(db, "b") == ERROR_NOT_FOUND && db_close(db) == OK);

    /* Without a database, at once. */
    put_file("empty", "a = 1\n");
    block = open_text("empty", OPEN_WRITE | OPEN_EMPTY);
    CHECK(file_is("empty", "") && block_close(block) == OK && file_is("empty", ""));
    remove_file("empty");
}

/* A file that isn't valid can be a database only with OPEN_EMPTY. */
static void test_over_broken(void)
{
    Database *db;
    Block *block;

    /* Corrected as text, before the database was flushed. */
    put_file("bad", "a = \nb = 1\n");
    db = open_file("bad", OPEN_WRITE | OPEN_EMPTY);
    block = open_text("bad", OPEN_WRITE);
    CHECK(reads(block, "a = \nb = 1\n"));
    write_all(block, "a =  1\nb = 1\n");
    CHECK(block_close(block) == OK && file_is("bad", "a =  1\nb = 1\n"));
    db_undo(db);
    CHECK(int_of(db, "a") == 1 && db_close(db) == OK);

    /* And after it. */
    put_file("bad", "a = \nb = 1\n");
    db = open_file("bad", OPEN_WRITE | OPEN_EMPTY);
    block = open_text("bad", OPEN_WRITE);
    CHECK(db_set_int(db, "c", 3) == OK && db_flush(db) == OK && file_is("bad", "c = 3\n"));
    write_all(block, "a = 1\nc = 3\n");
    CHECK(block_close(block) == OK && file_is("bad", "c = 3\na = 1\n") && int_of(db, "a") == 1);
    CHECK(db_close(db) == OK);
    remove_file("bad");
}

static void test_names(void)
{
    Database *db;
    Block *block;

    put_file("name", "# A\na = 1\n");
    db = open_file("name", OPEN_WRITE);
    block = open_text("name", OPEN_WRITE);
    change_name("name", "name.json");
    write_all(block, "a = 2\n");
    CHECK(flush_at(block, 1) == ERROR_BAD_TEXT && int_of(db, "a") == 1);
    write_all(block, "{\"a\": 2, \"n\": null}");
    CHECK(flush_at(block, 0) == OK && file_is("name.json", "{\"a\": 2, \"n\": null}"));
    CHECK(int_of(db, "a") == 2 && type_is(db, "n", DB_NULL));

    /* Another type of root, which only the exact text can give. */
    write_all(block, "[1, 2]");
    CHECK(flush_at(block, 0) == OK && type_is(db, "", DB_LIST) && int_of(db, "1") == 2);
    CHECK(db_set_int(db, "0", 5) == OK && db_flush(db) == OK);
    write_all(block, "{\"a\": 1}");
    CHECK(flush_at(block, 0) == ERROR_NOT_SUPPORTED && int_of(db, "0") == 5);
    write_all(block, "[1, 3]");
    CHECK(flush_at(block, 0) == OK && int_of(db, "0") == 5 && int_of(db, "1") == 3);

    /* Removed: it doesn't come back. */
    remove_file("name.json");
    write_all(block, "[1, 4]");
    CHECK(block_close(block) == OK && int_of(db, "1") == 4 && db_close(db) == OK);
    CHECK(db_error("name.json") == ERROR_FILE_NOT_FOUND);
}

static Stream *subscribe(Database *db, const char *key)
{
    Stream *changes = NULL;

    CHECK(db_subscribe(db, key, &changes) == OK && changes);
    if (!changes)
        test_end();
    return changes;
}

static void test_subscribers(void)
{
    Database *db;
    Block *block;

    put_file("heard", "a = 1\nb = 1\nc = 1\n");
    db = open_file("heard", OPEN_WRITE);
    Stream *a = subscribe(db, "a"), *b = subscribe(db, "b"), *all = subscribe(db, "");
    block = open_text("heard", OPEN_WRITE);
    write_all(block, "a = 1\nb = 2\nc = 1\n");
    CHECK(!heard(b) && block_flush(block, NULL) == OK && heard(b) && heard(all) && !heard(a));
    write_all(block, "a = 1\nb  =  2\nc = 1\n"); /* only spaces */
    CHECK(block_flush(block, NULL) == OK && !heard(all) && file_is("heard", "a = 1\nb  =  2\nc = 1\n"));
    write_all(block, "a = \n");
    CHECK(block_flush(block, NULL) == ERROR_BAD_TEXT && !heard(all));

    /* With changes of another. */
    CHECK(db_set_int(db, "c", 3) == OK && db_flush(db) == OK && heard(all));
    write_all(block, "a = 4\nb = 2\nc = 1\n");
    CHECK(block_close(block) == OK && heard(a) && heard(all) && !heard(b) && int_of(db, "c") == 3);

    /* A subscription keeps the database, so it is still a draft. */
    CHECK(db_close(db) == OK && stream_close(a) == OK && stream_close(b) == OK);
    block = open_text("heard", OPEN_WRITE);
    write_all(block, "z = 1\n");
    CHECK(!heard(all) && block_close(block) == OK && heard(all) && stream_close(all) == OK);
    CHECK(map_error("heard") == OK);
    remove_file("heard");
}

/* ---- Threads and leaks ---- */

#define ROUNDS 500

static atomic_int ended;
static char held_path[64]; /* somebody has it as a database all the time */
static char free_path[64];

/* Counts one key up in the text, which others change meanwhile. A database is open all the time, so it is
 * always a draft. */
static void edit_text(void *arg)
{
    char got[256], line[24];
    size_t size;

    (void)arg;
    for (int i = 1; i <= ROUNDS; i++) {
        Block *block = open_block(held_path, OPEN_WRITE);

        CHECK(block_read(block, 0, got, sizeof got - 1, &size) == OK);
        got[size] = '\0';
        snprintf(line, sizeof line, "text = %d\n", 1000 + i - 1);
        char *place = strstr(got, line);
        CHECK(place);
        snprintf(line, sizeof line, "%d", 1000 + i);
        if (place)
            CHECK(block_write(block, (uint64_t)(place - got) + 7, line, 4, NULL) == OK);
        CHECK(block_close(block) == OK);
    }
    atomic_fetch_add(&ended, 1);
}

static void count_key(void *arg)
{
    const char *key = arg;

    for (int i = 1; i <= ROUNDS; i++) {
        Database *db = open_db(held_path, OPEN_WRITE);

        CHECK(int_of(db, key) == 1000 + i - 1 && db_set_int(db, key, 1000 + i) == OK);
        CHECK(db_close(db) == OK);
    }
    atomic_fetch_add(&ended, 1);
}

/* As each kind, in the file of the others and in one that nobody else has. */
static void open_and_close(void *arg)
{
    Opened opened;

    (void)arg;
    for (int i = 0; i < ROUNDS; i++) {
        Way way = i % WAYS;
        Error e = open_way(&opened, way, held_path);

        CHECK(e == (way == MAPPED ? ERROR_FILE_OPEN : OK));
        if (e == OK)
            close_way(&opened);
        CHECK(open_way(&opened, way, free_path) == OK);
        close_way(&opened);
    }
    atomic_fetch_add(&ended, 1);
}

/* Without anybody who holds it, so that each kind meets all the others. */
static void meet(void *arg)
{
    Opened opened;

    for (int i = *(int *)arg; i < ROUNDS; i++) {
        Error e = open_way(&opened, i % WAYS, free_path);

        CHECK(e == OK || e == ERROR_FILE_BEING_WRITTEN || e == ERROR_FILE_OPEN);
        if (e == OK)
            close_way(&opened);
    }
    atomic_fetch_add(&ended, 1);
}

static void wait_for(int count)
{
    WAIT_SOON(atomic_load(&ended) == count);
    CHECK(atomic_load(&ended) == count);
    if (atomic_load(&ended) != count)
        test_end();
    atomic_store(&ended, 0);
}

static void test_threads(void)
{
    static int starts[4] = { 0, 1, 2, 3 };

    put_file("threads", "text = 1000\none = 1000\ntwo = 1000\n");
    put_file("alone", "a = 1\n");
    strcpy(held_path, path_of("threads"));
    strcpy(free_path, path_of("alone"));
    Database *db = open_file("threads", OPEN_READ);
    CHECK(thread_create("text", edit_text, NULL, STACK, PRIORITY_NORMAL));
    CHECK(thread_create("one", count_key, "one", STACK, PRIORITY_NORMAL));
    CHECK(thread_create("two", count_key, "two", STACK, PRIORITY_NORMAL));
    CHECK(thread_create("kinds", open_and_close, NULL, STACK, PRIORITY_NORMAL));
    wait_for(4);
    CHECK(int_of(db, "text") == 1000 + ROUNDS && int_of(db, "one") == 1000 + ROUNDS);
    CHECK(int_of(db, "two") == 1000 + ROUNDS && db_close(db) == OK);
    CHECK(file_is("threads", "text = 1500\none = 1500\ntwo = 1500\n"));

    for (int i = 0; i < 4; i++)
        CHECK(thread_create("meet", meet, &starts[i], STACK, PRIORITY_NORMAL));
    wait_for(4);
    CHECK(db_error("alone") == OK && map_error("alone") == OK && file_is("alone", "a = 1\n"));
    remove_file("threads");
    remove_file("alone");
}

static void test_leaks(void)
{
    size_t before = 0;

    for (int i = 0; i < 31; i++) {
        if (i == 1) /* the first may leave something for the next ones */
            before = mem_free_size();
        test_both_change();
        test_broken();
        test_emptying();
        test_over_broken();
        test_names();
    }
    CHECK(mem_free_size() + 4096 > before);
}

/* ---- Only in one place ---- */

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
    Block *block;

    CHECK(text != NULL);
    if (!text)
        test_end();
    memset(text, 'a', SIZE);
    memcpy(text, "b = \"", 5);
    strcpy(text + SIZE - 1, "\"");
    put_file("full", "a = 1\n");
    db = open_file("full", OPEN_READ);
    block = open_text("full", OPEN_WRITE);
    write_all(block, text);
    set_keep_free(mem_free_size());
    CHECK(flush_at(block, 0) == ERROR_FILE_NO_SPACE && file_is("full", "a = 1\n") && int_of(db, "a") == 1);
    set_keep_free(2 * MB);
    CHECK(flush_at(block, 0) == OK && type_is(db, "b", DB_TEXT) && type_error(db, "a") == ERROR_NOT_FOUND);
    CHECK(block_close(block) == OK && db_close(db) == OK);
    remove_file("full");
    mem_free(text);
}

static void test_card_gone(void)
{
    Database *db;
    Block *written, *unchanged, *abandoned, *plain;

    put_file("gone", "a = 1\n");
    put_file("plain", "a = 1\n");
    db = open_file("gone", OPEN_READ);
    written = open_text("gone", OPEN_WRITE);
    unchanged = open_text("gone", OPEN_WRITE);
    abandoned = open_text("gone", OPEN_WRITE | OPEN_EMPTY);
    plain = open_text("plain", OPEN_WRITE);
    write_all(written, "a = 2\n");
    take_out(&cards[0]);
    /* Not the flush: fs refuses the file a moment before the resolver knows. */
    WAIT_SOON(block_write(written, 0, "a", 1, NULL) == ERROR_GONE);
    CHECK(block_flush(written, NULL) == ERROR_GONE && db_close(db) == OK);
    CHECK(block_close(written) == ERROR_GONE && block_close(unchanged) == OK);
    CHECK(block_abandon(abandoned) == OK && block_close(plain) == OK);
    put_in(&cards[0]);
    WAIT_SOON(card_next(NULL) != NULL);
    CHECK(file_is("gone", "a = 1\n"));
    remove_file("gone");
    remove_file("plain");
}

static void test_files_in(const char *where)
{
    folder = where;
    test_table();
    test_refused_opens();
    test_exact_text();
    test_not_written();
    test_both_change();
    test_two_drafts();
    test_broken();
    test_emptying();
    test_over_broken();
    test_names();
    test_subscribers();
    test_threads();
    test_leaks();
}

void kernel_main(void)
{
    make_card(&cards[0], 8000, 2); /* 4 MB */
    resolver_init();
    fs_init();
    ramdisk_init();
    drivers_start(drivers);
    fs_start();
    test_files_in("/tmp");
    test_full();
    put_in(&cards[0]);
    WAIT_SOON(card_next(NULL) != NULL);
    test_files_in("/sd");
    test_card_gone();
    drivers_stop();
    test_end();
}
