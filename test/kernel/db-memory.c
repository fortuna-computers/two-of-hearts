/* Keys, and databases in memory: every change with its errors, limits, and reading during an update. */
#include "resolver/db-memory.h"

#include <stdlib.h>

#include "kernel.h"
#include "log.h"
#include "resolver/db-key.h"
#include "resolver/json.h"
#include "test.h"

#define KEEP_FREE (1024 * 1024)

static MemoryDatabase *db;

/* ---- Help ---- */

static MemoryDatabase *from_json(const char *json)
{
    Node *root;
    int line;

    CHECK(json_read(json, strlen(json), KEEP_FREE, &root, &line) == OK);
    return db_memory_create(root);
}

static void start(const char *json)
{
    if (db)
        db_memory_free(db);
    db = from_json(json);
}

/* All the values, as JSON; to be freed. */
static char *text_of(MemoryDatabase *from)
{
    Node *root;
    char *text, *copy;
    size_t size;

    CHECK(db_memory_prepare(from, (DbChange[]){ { 0 } }, &root) == OK);
    CHECK(json_write(root, &text, &size) == OK);
    db_memory_drop(from, root);
    copy = malloc(size + 1);
    memcpy(copy, text, size);
    copy[size] = '\0';
    mem_free(text);
    return copy;
}

/* The same values in the same order? */
static bool has(const char *json)
{
    MemoryDatabase *other = from_json(json);
    char *found = text_of(db), *expected = text_of(other);
    bool same = strcmp(found, expected) == 0;

    if (!same) {
        test_print("found: ");
        test_print(found);
    }
    db_memory_free(other);
    free(found);
    free(expected);
    return same;
}

#define UPDATE(...) db_memory_update(db, (DbChange[]){ __VA_ARGS__, { 0 } })

static DbChange set_int(const char *key, int64_t integer)
{
    return (DbChange){ .action = DB_SET, .key = key,
                       .value = { .type = DB_INT, .integer = integer } };
}

static DbChange set_text(const char *key, const char *text)
{
    return (DbChange){ .action = DB_SET, .key = key,
                       .value = { .type = DB_TEXT, .text = (char *)text } };
}

static DbChange set_empty(const char *key, DbType type)
{
    return (DbChange){ .action = DB_SET, .key = key, .value.type = type };
}

static DbChange removal(const char *key)
{
    return (DbChange){ .action = DB_REMOVE, .key = key };
}

static DbChange move(const char *key, const char *new_key, bool replace)
{
    return (DbChange){ .action = DB_MOVE, .key = key, .new_key = new_key, .replace = replace };
}

static DbChange comment(const char *key, const char *text)
{
    return (DbChange){ .action = DB_COMMENT, .key = key, .value.text = (char *)text };
}

static bool comment_is(const char *key, const char *expected)
{
    char text[64];
    size_t needed;

    return db_memory_get_comment(db, key, text, sizeof text, &needed) == OK &&
           strcmp(text, expected) == 0 && needed == strlen(expected) + 1;
}

static int64_t int_of(const char *key)
{
    DbValue value = { 0 };

    return db_memory_get(db, key, &value) == OK && value.type == DB_INT ? value.integer : -1;
}

static Error get_error(const char *key)
{
    DbValue value = { 0 };

    return db_memory_get(db, key, &value);
}

/* ---- Keys ---- */

static bool key_reads(const char *key, const char *first, const char *rest)
{
    char name[32];

    return db_key_next(&key, name, sizeof name) == OK && strcmp(name, first) == 0 &&
           (rest ? key && strcmp(key, rest) == 0 : !key);
}

static bool key_writes(const char *name, const char *expected)
{
    char key[32], small[4] = "abc";
    size_t size = strlen(expected) + 1;

    return db_key_write(name, key, sizeof key) == size && strcmp(key, expected) == 0 &&
           db_key_write(name, small, 1) == size && small[1] == 'b' && key_reads(key, name, NULL);
}

static void test_keys(void)
{
    static const char *const wrong[] = { "", "/a", "~", "a~", "~3", "~2a", "a~2", "~/a", "~~0" };
    const char *key = "abc";
    char name[4];

    CHECK(key_reads("a", "a", NULL) && key_reads("a/b/c", "a", "b/c") && key_reads("a/", "a", ""));
    CHECK(key_reads("~0~1x~01/b", "~/x~1", "b") && key_reads("~2/a", "", "a"));
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        key = wrong[i];
        CHECK(db_key_next(&key, name, sizeof name) == ERROR_BAD_REQUEST);
    }
    key = "abc";
    CHECK(db_key_next(&key, name, 3) == ERROR_BAD_REQUEST);
    key = "abc";
    CHECK(db_key_next(&key, name, 4) == OK && strcmp(name, "abc") == 0);
    CHECK(key_writes("a", "a") && key_writes("", "~2") && key_writes("a/b~c", "a~1b~0c"));
}

/* ---- Reading ---- */

typedef struct {
    Names names; /* first */
    char all[64];
    int count, stop_at;
} List;

static Error add_name(Names *names, const char *name, const Details *details)
{
    List *list = (List *)names;
    DbValue value;

    CHECK(!details);
    CHECK(db_memory_get(db, "", &value) == OK); /* no lock is held */
    if (++list->count == list->stop_at)
        return ERROR_GONE;
    if (strlen(list->all) + strlen(name) + 2 < sizeof list->all) {
        strcat(list->all, name);
        strcat(list->all, ",");
    }
    return OK;
}

static bool lists(const char *inside, const char *expected)
{
    List list = { .names.add = add_name };

    return db_memory_list(db, inside, &list.names) == OK && strcmp(list.all, expected) == 0;
}

static void test_reading(void)
{
    char text[8] = "";
    DbValue value = { .text = text, .text_size = sizeof text };
    List list = { .names.add = add_name, .stop_at = 2 };

    start("{\"n\": null, \"t\": true, \"i\": -5, \"d\": 1.5, \"s\": \"ab\", \"a\": [7, [8]],"
          " \"o\": {\"x/y\": {\"~\": 1}, \"\": 2}, \"e\": []}");
    CHECK(db_memory_get(db, "n", &value) == OK && value.type == DB_NULL);
    CHECK(db_memory_get(db, "t", &value) == OK && value.type == DB_BOOL && value.boolean);
    CHECK(db_memory_get(db, "i", &value) == OK && value.type == DB_INT && value.integer == -5);
    CHECK(db_memory_get(db, "d", &value) == OK && value.type == DB_DECIMAL && value.decimal == 1.5);
    CHECK(db_memory_get(db, "s", &value) == OK && value.type == DB_TEXT && !strcmp(text, "ab") &&
          value.text_size == 3);
    value.text_size = 2;
    CHECK(db_memory_get(db, "s", &value) == ERROR_BAD_REQUEST && value.text_size == 3);
    CHECK(db_memory_get(db, "a", &value) == OK && value.type == DB_LIST);
    CHECK(db_memory_get(db, "", &value) == OK && value.type == DB_OBJECT);
    CHECK(int_of("a/1/0") == 8 && int_of("o/x~1y/~0") == 1 && int_of("o/~2") == 2);
    CHECK(get_error("a/2") == ERROR_NOT_FOUND && get_error("a/-") == ERROR_NOT_FOUND);
    CHECK(get_error("a/00") == ERROR_NOT_FOUND && get_error("i/x") == ERROR_NOT_FOUND);
    CHECK(get_error("none/x/y") == ERROR_NOT_FOUND);
    CHECK(get_error("none/~x") == ERROR_BAD_REQUEST && get_error("a//0") == ERROR_BAD_REQUEST);

    CHECK(lists("", "n,t,i,d,s,a,o,e,") && lists("o", "x/y,,") && lists("a", "0,1,"));
    CHECK(lists("e", ""));
    list.stop_at = 2;
    CHECK(db_memory_list(db, "", &list.names) == ERROR_GONE && list.count == 2);
    CHECK(db_memory_list(db, "i", &list.names) == ERROR_WRONG_TYPE);
    CHECK(db_memory_list(db, "none", &list.names) == ERROR_NOT_FOUND);
    CHECK(db_memory_list(db, "~", &list.names) == ERROR_BAD_REQUEST);
}

/* ---- Changes ---- */

static void test_set(void)
{
    start("{\"a\": 1, \"o\": {\"x\": {\"y\": 1}, \"z\": 2}, \"l\": [1, 2]}");
    CHECK(UPDATE(set_int("a", 5), set_int("b", 6), set_int("o/x", 7), set_int("o/w", 8)) == OK);
    CHECK(has("{\"a\": 5, \"o\": {\"x\": 7, \"z\": 2, \"w\": 8}, \"l\": [1, 2], \"b\": 6}"));
    CHECK(UPDATE(set_int("l/-", 3), set_int("l/3", 4), set_int("l/0", 0)) == OK);
    CHECK(UPDATE(set_empty("n", DB_LIST), set_empty("n/-", DB_OBJECT), set_int("n/0/k", 1)) == OK);
    CHECK(UPDATE(set_empty("a", DB_NULL), removal("o"), set_text("~2", "\"\n")) == OK);
    CHECK(has("{\"a\": null, \"l\": [0, 2, 3, 4], \"b\": 6, \"n\": [{\"k\": 1}], \"\": \"\\\"\\n\"}"));
    CHECK(UPDATE(set_int("n/0", 1)) == OK && int_of("n/0") == 1);

    CHECK(UPDATE(set_int("none/x", 1)) == ERROR_NOT_FOUND);
    CHECK(UPDATE(set_int("b/x/y", 1)) == ERROR_NOT_FOUND);
    CHECK(UPDATE(set_int("b/x", 1)) == ERROR_WRONG_TYPE);
    CHECK(UPDATE(set_int("l/5", 1)) == ERROR_NOT_FOUND);
    CHECK(UPDATE(set_int("l/01", 1)) == ERROR_NOT_FOUND);
    CHECK(UPDATE(set_int("l/x", 1)) == ERROR_NOT_FOUND);
    CHECK(UPDATE(set_int("l/~2", 1)) == ERROR_NOT_FOUND);
    CHECK(UPDATE(set_int("l/99999999999999999999999", 1)) == ERROR_NOT_FOUND);
    CHECK(UPDATE(set_int("l/-/x", 1)) == ERROR_NOT_FOUND);
    CHECK(UPDATE(set_int("c~", 1)) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(set_int("none//x", 1)) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(set_int("\xff", 1)) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(set_text("c", "\xc3")) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(set_empty("c", (DbType)(DB_OBJECT + 1))) == ERROR_BAD_REQUEST);
    CHECK(UPDATE({ .action = (DbAction)(DB_COMMENT + 1), .key = "a" }) == ERROR_BAD_REQUEST);

    /* The root can be of any type. */
    CHECK(UPDATE(set_int("", 3)) == OK && has("3"));
    CHECK(UPDATE(set_int("a", 3)) == ERROR_WRONG_TYPE);
    CHECK(UPDATE(set_empty("", DB_LIST), set_int("-", 1), set_int("-", 2)) == OK && has("[1, 2]"));
    CHECK(UPDATE(set_int("0", 5), removal("1")) == OK && has("[5]"));
    CHECK(UPDATE(set_int("0", 6), removal("1")) == ERROR_NOT_FOUND && has("[5]"));
    CHECK(UPDATE(set_empty("", DB_OBJECT), set_int("a", 3)) == OK && has("{\"a\": 3}"));
}

static void test_remove(void)
{
    start("{\"a\": 1, \"o\": {\"x\": {\"y\": 1}, \"z\": 2}, \"l\": [0, 1, 2, 3]}");
    CHECK(UPDATE(removal("a"), removal("o/x"), removal("l/1")) == OK);
    CHECK(has("{\"o\": {\"z\": 2}, \"l\": [0, 2, 3]}"));
    CHECK(UPDATE(removal("l/0"), removal("l/0"), set_int("l/1", 4)) == OK);
    CHECK(has("{\"o\": {\"z\": 2}, \"l\": [3, 4]}"));
    CHECK(UPDATE(removal("a")) == ERROR_NOT_FOUND && UPDATE(removal("l/2")) == ERROR_NOT_FOUND);
    CHECK(UPDATE(removal("l/-")) == ERROR_NOT_FOUND && UPDATE(removal("o/z/x")) == ERROR_NOT_FOUND);
    CHECK(UPDATE(removal("")) == ERROR_BAD_REQUEST);
}

static void test_move(void)
{
    start("{\"a\": 1, \"b\": {\"x\": 2}, \"c\": 3, \"l\": [0, 1, 2, 3], \"m\": []}");
    CHECK(UPDATE(move("a", "d", false)) == OK);
    CHECK(has("{\"b\": {\"x\": 2}, \"c\": 3, \"l\": [0, 1, 2, 3], \"m\": [], \"d\": 1}"));
    CHECK(UPDATE(move("d", "c", false)) == ERROR_FILE_EXISTS);
    CHECK(UPDATE(move("d", "c", true), move("b", "m/-", false)) == OK);
    CHECK(has("{\"c\": 1, \"l\": [0, 1, 2, 3], \"m\": [{\"x\": 2}]}"));
    /* In a list: the position is the one after it was taken out. */
    CHECK(UPDATE(move("l/0", "l/2", false)) == OK && int_of("l/2") == 0 && int_of("l/0") == 1);
    CHECK(UPDATE(move("l/2", "l/0", false)) == OK && int_of("l/0") == 0 && int_of("l/3") == 3);
    CHECK(UPDATE(move("l/0", "l/3", false)) == OK && int_of("l/3") == 0);
    CHECK(UPDATE(move("l/3", "l/4", false)) == ERROR_NOT_FOUND);
    CHECK(UPDATE(move("c", "l/0", false), move("m/0/x", "m/0/y", false)) == OK);
    CHECK(UPDATE(move("m/0", "o", false)) == OK);
    CHECK(has("{\"l\": [1, 1, 2, 3, 0], \"m\": [], \"o\": {\"y\": 2}}"));
    CHECK(UPDATE(move("o/y", "o", true)) == OK && int_of("o") == 2); /* over what it was in */

    CHECK(UPDATE(move("o", "o", false)) == OK && UPDATE(move("l/1", "l/1", false)) == OK);
    CHECK(UPDATE(move("none", "none", false)) == ERROR_NOT_FOUND);
    CHECK(UPDATE(move("none", "p", false)) == ERROR_NOT_FOUND);
    CHECK(UPDATE(move("l", "l/0/x", false)) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(move("l", "", true)) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(move("", "p", false)) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(move("l", "p~", false)) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(move("l", "none/p", false)) == ERROR_NOT_FOUND);
    CHECK(UPDATE(move("l", "o/p", false)) == ERROR_WRONG_TYPE);
    CHECK(has("{\"l\": [1, 1, 2, 3, 0], \"m\": [], \"o\": 2}"));
}

static void test_comments(void)
{
    char text[4] = "";
    size_t needed;

    start("{\"a\": 1, \"o\": {\"x\": 1}, \"l\": [1, 2]}");
    CHECK(comment_is("a", "") && comment_is("", ""));
    CHECK(UPDATE(comment("a", "one\n\ttwo"), comment("o/x", "x"), comment("l/1", "second"),
                 comment("", "all")) == OK);
    CHECK(comment_is("a", "one\n\ttwo") && comment_is("o/x", "x") && comment_is("l/1", "second"));
    /* A value that changes keeps it, and one that moves takes it along. */
    CHECK(UPDATE(set_int("a", 2), move("o/x", "y", false), removal("l/0"), move("l/0", "z", false),
                 set_empty("o", DB_LIST)) == OK);
    CHECK(comment_is("a", "one\n\ttwo") && comment_is("y", "x") && comment_is("z", "second"));
    CHECK(comment_is("o", "") && comment_is("", "all"));
    CHECK(UPDATE(move("y", "a", true)) == OK && comment_is("a", "x"));
    CHECK(UPDATE(comment("a", NULL), set_empty("", DB_OBJECT)) == OK && comment_is("", "all"));
    CHECK(get_error("a") == ERROR_NOT_FOUND);

    CHECK(UPDATE(comment("a", "x")) == ERROR_NOT_FOUND);
    CHECK(UPDATE(comment("", "a\rb")) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(comment("", "\x7f")) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(comment("", "\xff")) == ERROR_BAD_REQUEST);
    CHECK(db_memory_get_comment(db, "", text, 3, &needed) == ERROR_BAD_REQUEST && needed == 4);
    CHECK(db_memory_get_comment(db, "", text, 4, NULL) == OK && strcmp(text, "all") == 0);
    CHECK(db_memory_get_comment(db, "a", text, 4, NULL) == ERROR_NOT_FOUND);
}

/* All or nothing, also with several changes in the same value of the first level. */
static void test_together(void)
{
    static const char before[] = "{\"o\": {\"x\": 1, \"y\": 2}, \"l\": [1, 2], \"p\": {\"q\": 1}}";
    Node *next;

    start(before);
    CHECK(UPDATE(set_int("o/x", 5), set_int("o/z", 6), removal("o/y"), removal("p"),
                 move("l", "k", false), comment("k", "c"), set_int("new", 1), removal("none"))
          == ERROR_NOT_FOUND);
    CHECK(has(before) && comment_is("l", ""));
    CHECK(UPDATE(set_empty("", DB_LIST), set_int("-", 1), set_int("5", 1)) == ERROR_NOT_FOUND);
    CHECK(has(before));
    CHECK(UPDATE(set_int("o/x", 5), set_int("o/z", 6), removal("o/y")) == OK);
    CHECK(has("{\"o\": {\"x\": 5, \"z\": 6}, \"l\": [1, 2], \"p\": {\"q\": 1}}"));

    /* In two halves. */
    CHECK(db_memory_prepare(db, (DbChange[]){ set_int("o/x", 7), removal("p"), { 0 } }, &next)
          == OK);
    CHECK(int_of("o/x") == 5 && int_of("p/q") == 1);
    db_memory_drop(db, next);
    CHECK(int_of("o/x") == 5 && int_of("p/q") == 1);
    CHECK(db_memory_prepare(db, (DbChange[]){ set_int("o/x", 7), removal("p"), { 0 } }, &next)
          == OK);
    db_memory_accept(db, next);
    CHECK(int_of("o/x") == 7 && get_error("p") == ERROR_NOT_FOUND && int_of("l/1") == 2);
}

/* ---- Limits ---- */

/* "a/a/a", with this many names. */
static char *deep_key(char *key, int names)
{
    for (int i = 0; i < names; i++)
        memcpy(key + i * 2, "a/", 2);
    key[names * 2 - 1] = '\0';
    return key;
}

static void test_levels(void)
{
    char key[80];

    start("{}");
    for (int level = 1; level < DB_LEVELS; level++)
        CHECK(UPDATE(set_empty(deep_key(key, level), DB_OBJECT)) == OK);
    CHECK(UPDATE(set_empty(deep_key(key, DB_LEVELS), DB_OBJECT)) == OK);
    CHECK(UPDATE(set_int(deep_key(key, DB_LEVELS + 1), 1)) == ERROR_BAD_REQUEST);
    CHECK(get_error(deep_key(key, DB_LEVELS + 1)) == ERROR_NOT_FOUND);
    CHECK(get_error(deep_key(key, DB_LEVELS)) == OK);

    /* What moves takes its levels along. */
    CHECK(UPDATE(set_empty("b", DB_OBJECT), move("a", "b/a", false)) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(set_empty("b", DB_OBJECT), move("a/a", "b/a", false)) == OK);
    CHECK(UPDATE(set_empty("c", DB_OBJECT), set_empty("c/c", DB_OBJECT),
                 move("b/a", "c/c/a", false)) == ERROR_BAD_REQUEST);
}

#define MANY 5000

static void test_many(void)
{
    DbChange *changes = calloc(MANY + 1, sizeof *changes); /* large: not static, for the Nano */
    char (*keys)[8] = malloc(MANY * sizeof *keys);
    uint64_t begin = time_now_us(), end;
    int found = 0;

    start("{\"o\": {}}");
    for (int i = 0; i < MANY; i++) {
        snprintf(keys[i], sizeof keys[i], "k%d", i);
        changes[i] = set_int(keys[i], i);
    }
    CHECK(db_memory_update(db, changes) == OK);
    for (int i = 0; i < MANY; i++)
        found += int_of(keys[i]) == i;
    CHECK(found == MANY);
    /* Every second one goes, and those that are left are still found, in their order. */
    for (int i = 0; i < MANY / 2; i++)
        changes[i] = removal(keys[i * 2]);
    changes[MANY / 2] = (DbChange){ 0 };
    CHECK(db_memory_update(db, changes) == OK);
    found = 0;
    for (int i = 0; i < MANY; i++)
        found += i % 2 ? int_of(keys[i]) == i : get_error(keys[i]) == ERROR_NOT_FOUND;
    CHECK(found == MANY);
    CHECK(UPDATE(set_int("k0", 7), move("k1", "k2", false), move("k3", "o/k", false)) == OK);
    CHECK(int_of("k0") == 7 && int_of("k2") == 1 && int_of("o/k") == 3 && int_of("k4999") == 4999);
    CHECK(get_error("k1") == ERROR_NOT_FOUND && get_error("k3") == ERROR_NOT_FOUND);
    end = time_now_us();
    free(changes);
    free(keys);
    log_info("test", "%d keys: set, found and half of them removed in %u ms", MANY,
             (unsigned)((end - begin) / 1000));
}

/* ---- Memory and threads ---- */

/* One of everything, with a failure in the middle. */
static void use_all(void)
{
    start("{\"a\": 1, \"o\": {\"x\": {\"y\": \"text\"}, \"z\": 2}, \"l\": [1, {\"m\": []}]}");
    CHECK(UPDATE(set_text("a", "b"), comment("o", "c"), move("o/x", "l/0", false), removal("l/1"),
                 set_empty("o", DB_LIST), move("l", "n", false)) == OK);
    CHECK(UPDATE(set_text("a", "c"), comment("n", "d"), move("n/0", "a", false))
          == ERROR_FILE_EXISTS);
    CHECK(UPDATE(set_text("", "c")) == OK);
}

static void test_memory(void)
{
    enum { ROUNDS = 100 };

    use_all();
    size_t before = mem_free_size();
    for (int i = 0; i < ROUNDS; i++)
        use_all();
    size_t after = mem_free_size();
    CHECK(after + ROUNDS * 16 > before); /* less than a block for each round */
}

static atomic_bool stop, reader_ended;
static atomic_int rounds;

/* A text and a name change together: each is always seen whole. */
static void read_all_the_time(void *arg)
{
    int wrong = 0;

    (void)arg;
    while (!atomic_load(&stop)) {
        char text[16];
        DbValue value = { .text = text, .text_size = sizeof text };
        List list = { .names.add = add_name };

        wrong += db_memory_get(db, "o/t", &value) != OK || strlen(text) + 1 != value.text_size ||
                 (strcmp(text, "one") != 0 && strcmp(text, "and two") != 0);
        wrong += db_memory_list(db, "", &list.names) != OK ||
                 (strcmp(list.all, "o,one,") != 0 && strcmp(list.all, "o,and two,") != 0);
        atomic_fetch_add(&rounds, 1);
    }
    CHECK(wrong == 0);
    atomic_store(&reader_ended, true);
}

static void test_threads(void)
{
    start("{\"o\": {\"t\": \"one\"}, \"one\": 1}");
    CHECK(thread_create("reader", read_all_the_time, NULL, 8192, PRIORITY_NORMAL));
    WAIT_SOON(atomic_load(&rounds) > 0);
    for (int i = 0; i < 500; i++) {
        CHECK(UPDATE(set_text("o/t", "and two"), move("one", "and two", false)) == OK);
        CHECK(UPDATE(set_text("o/t", "one"), move("and two", "one", false)) == OK);
        if (i % 50 == 0)
            thread_sleep(1);
    }
    atomic_store(&stop, true);
    WAIT_SOON(atomic_load(&reader_ended));
    CHECK(atomic_load(&reader_ended) && atomic_load(&rounds) > 1);
}

void kernel_main(void)
{
    test_keys();
    test_reading();
    test_set();
    test_remove();
    test_move();
    test_comments();
    test_together();
    test_levels();
    test_many();
    test_memory();
    test_threads();
    db_memory_free(db);
    db = db_memory_create(NULL);
    CHECK(has("{}"));
    db_memory_free(db);
    test_end();
}
