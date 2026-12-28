/* The calls of databases, on modules of the test's own and the folders of ramdisk. */
#include "database.h"

#include <math.h>
#include <stdlib.h>

#include "kernel.h"
#include "part.h"
#include "ramdisk.h"
#include "resolver/db-memory.h"
#include "resolver/folder.h"
#include "resolver/json.h"
#include "test.h"

#define STACK 16384

/* ---- /dev/fake/screen: values in a struct, which only make sense in a range ---- */

typedef struct {
    int64_t width, height;
    double scale;
    bool on;
    char name[16];
} Screen;

static const Screen first_screen = { 640, 480, 1.5, true, "PC" };
static Screen screen;
static Lock screen_lock;
static atomic_int updates;        /* calls of all the updates below */
static atomic_bool waits, waiting; /* the update of the screen waits while the first is set */

static Error get_screen(Resource *resource, const char *key, DbValue *value)
{
    Error e = OK;

    (void)resource;
    lock(&screen_lock);
    if (strcmp(key, "width") == 0)
        *value = (DbValue){ .type = DB_INT, .integer = screen.width };
    else if (strcmp(key, "height") == 0)
        *value = (DbValue){ .type = DB_INT, .integer = screen.height };
    else if (strcmp(key, "scale") == 0)
        *value = (DbValue){ .type = DB_DECIMAL, .decimal = screen.scale };
    else if (strcmp(key, "on") == 0)
        *value = (DbValue){ .type = DB_BOOL, .boolean = screen.on };
    else if (strcmp(key, "name") == 0)
        e = db_value_set_text(value, screen.name);
    else
        e = ERROR_NOT_FOUND; /* also for "" */
    unlock(&screen_lock);
    return e;
}

static Error list_screen(Resource *resource, const char *inside, Names *names)
{
    static const char *const keys[] = { "width", "height", "scale", "on", "name" };
    Error e = *inside ? ERROR_NOT_FOUND : OK;

    (void)resource;
    for (size_t i = 0; i < sizeof keys / sizeof keys[0] && e == OK; i++)
        e = names_add(names, keys[i], NULL);
    return e;
}

static Error change_screen(Screen *s, const DbChange *c)
{
    const DbValue *value = &c->value;

    if (c->action != DB_SET)
        return ERROR_NOT_SUPPORTED;
    if (strcmp(c->key, "width") == 0 || strcmp(c->key, "height") == 0) {
        if (value->type != DB_INT || value->integer < 100 || value->integer > 2000)
            return ERROR_BAD_REQUEST;
        *(c->key[0] == 'w' ? &s->width : &s->height) = value->integer;
        return OK;
    }
    if (strcmp(c->key, "scale") == 0 && value->type == DB_DECIMAL) {
        s->scale = value->decimal;
        return OK;
    }
    if (strcmp(c->key, "on") == 0 && value->type == DB_BOOL) {
        s->on = value->boolean;
        return OK;
    }
    if (strcmp(c->key, "name") == 0 && value->type == DB_TEXT &&
        strlen(value->text) < sizeof s->name) {
        strcpy(s->name, value->text);
        return OK;
    }
    return ERROR_BAD_REQUEST;
}

static Error update_screen(Resource *resource, const DbChange *changes)
{
    Error e = OK;

    (void)resource;
    atomic_fetch_add(&updates, 1);
    if (atomic_load(&waits)) {
        atomic_store(&waiting, true);
        while (atomic_load(&waits))
            thread_sleep(1);
    }
    lock(&screen_lock);
    Screen new = screen;
    for (; changes->action && e == OK; changes++)
        e = change_screen(&new, changes);
    if (e == OK)
        screen = new;
    unlock(&screen_lock);
    return e;
}

static Resource screen_resource = { .type = RESOURCE_DATABASE, .list = list_screen,
                                    .get = get_screen, .update = update_screen };
static Resource fixed_resource = { .type = RESOURCE_DATABASE, .list = list_screen,
                                   .get = get_screen };

/* ---- /dev/fake/values and /dev/fake/list: any values, with comments ---- */

typedef struct {
    Resource resource; /* first */
    MemoryDatabase *db;
} Values;

static atomic_int gets; /* calls of get_value */

static Error list_values(Resource *resource, const char *inside, Names *names)
{
    return db_memory_list(((Values *)resource)->db, inside, names);
}

static Error get_value(Resource *resource, const char *key, DbValue *value)
{
    atomic_fetch_add(&gets, 1);
    return db_memory_get(((Values *)resource)->db, key, value);
}

static Error get_values_comment(Resource *resource, const char *key, char *text, size_t size,
                                size_t *needed)
{
    return db_memory_get_comment(((Values *)resource)->db, key, text, size, needed);
}

static Error update_values(Resource *resource, const DbChange *changes)
{
    static atomic_bool running;

    CHECK(!atomic_exchange(&running, true)); /* one at a time */
    atomic_fetch_add(&updates, 1);
    Error e = db_memory_update(((Values *)resource)->db, changes);
    atomic_store(&running, false);
    return e;
}

#define VALUES { .resource = { .type = RESOURCE_DATABASE, .list = list_values, .get = get_value, \
                               .get_comment = get_values_comment, .update = update_values } }
static Values values = VALUES, list = VALUES;

/* The two are never changed at once by the tests. */
static void fill(Values *v, const char *json)
{
    Node *root;
    int line;

    CHECK(json_read(json, strlen(json), 1024 * 1024, &root, &line) == OK);
    if (v->db)
        db_memory_free(v->db);
    v->db = db_memory_create(root);
}

/* What the module has, whatever is changed and not flushed. */
static bool has(const Values *v, const char *json)
{
    Node *root, *expected;
    char *text, *right;
    size_t size, right_size;
    int line;

    CHECK(db_memory_prepare(v->db, (DbChange[]){ { 0 } }, &root) == OK);
    CHECK(json_write(root, &text, &size) == OK);
    db_memory_drop(v->db, root);
    CHECK(json_read(json, strlen(json), 1024 * 1024, &expected, &line) == OK);
    CHECK(json_write(expected, &right, &right_size) == OK);
    node_free(expected);
    bool same = size == right_size && memcmp(text, right, size) == 0;
    if (!same) {
        text[size - 1] = '\0';
        test_print("found: ");
        test_print(text);
        test_print("\n");
    }
    mem_free(text);
    mem_free(right);
    return same;
}

/* ---- The module ---- */

static Resource stream = { .type = RESOURCE_STREAM };
static Resource block = { .type = RESOURCE_BLOCK };
static Resource empty = { .type = RESOURCE_DATABASE };

static Error open_fake(void *instance, const char *inside, unsigned how, Resource **resource)
{
    static const struct {
        const char *name;
        Resource *resource;
    } all[] = {
        { "screen", &screen_resource }, { "fixed", &fixed_resource }, { "values", &values.resource },
        { "list", &list.resource }, { "stream", &stream }, { "block", &block }, { "empty", &empty },
    };

    (void)instance;
    for (size_t i = 0; i < sizeof all / sizeof all[0]; i++)
        if (strcmp(all[i].name, inside) == 0) {
            *resource = all[i].resource;
            return how & OPEN_NEW ? ERROR_FILE_EXISTS : OK;
        }
    return ERROR_FILE_NOT_FOUND;
}

/* ---- Help ---- */

static Database *open_db(const char *path, unsigned how)
{
    Database *db = NULL;
    int line = 5;

    CHECK(db_open(path, how, &db, &line, 0) == OK && db && line == 0);
    if (!db)
        test_end();
    return db;
}

static int64_t int_of(Database *db, const char *key)
{
    int64_t value = -1;

    CHECK(db_get_int(db, key, &value) == OK || value == -1);
    return value;
}

static bool text_is(Database *db, const char *key, const char *expected)
{
    char text[64];
    size_t needed = 0;

    return db_get_text(db, key, text, sizeof text, &needed) == OK &&
           strcmp(text, expected) == 0 && needed == strlen(expected) + 1;
}

static bool comment_is(Database *db, const char *key, const char *expected)
{
    char text[64];
    size_t needed = 0;

    return db_get_comment(db, key, text, sizeof text, &needed) == OK &&
           strcmp(text, expected) == 0 && needed == strlen(expected) + 1;
}

static Error type_error(Database *db, const char *key)
{
    DbType type;

    return db_get_type(db, key, &type);
}

static bool type_is(Database *db, const char *key, DbType expected)
{
    DbType type;

    return db_get_type(db, key, &type) == OK && type == expected;
}

/* ---- Tests ---- */

static void test_open(void)
{
    static const struct {
        const char *path;
        unsigned how;
        Error error;
    } wrong[] = {
        { "/dev/fake/stream", OPEN_READ, ERROR_WRONG_TYPE },
        { "/dev/fake/block", OPEN_WRITE, ERROR_WRONG_TYPE },
        { "/dev/fake/none", OPEN_READ, ERROR_FILE_NOT_FOUND },
        { "/dev/fake/none", OPEN_WRITE | OPEN_CREATE, ERROR_FILE_NOT_FOUND },
        { "/none/x", OPEN_READ, ERROR_FILE_NOT_FOUND },
        { "screen", OPEN_READ, ERROR_FILE_BAD_NAME },
        { "/dev/fake/screen", OPEN_CREATE, ERROR_BAD_REQUEST },
        { "/dev/fake/screen", OPEN_WRITE | OPEN_EMPTY, ERROR_BAD_REQUEST },
        { "/dev/fake/screen", OPEN_WRITE | OPEN_END, ERROR_BAD_REQUEST },
        { "/dev/fake/screen", OPEN_WRITE | OPEN_NEW, ERROR_FILE_EXISTS },
        { "/tmp/file", OPEN_READ, ERROR_NOT_SUPPORTED },
    };
    OpenResource *file;
    Database *db;

    CHECK(resolver_open("/tmp/file", OPEN_WRITE | OPEN_CREATE, &file) == OK);
    resolver_close(file);
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        int line = 5;

        db = (Database *)&line;
        Error e = db_open(wrong[i].path, wrong[i].how, &db, &line, 0);
        if (e != wrong[i].error || db || line != 0) {
            test_print(wrong[i].path);
            test_print(": ");
            test_print(error_text(e));
            test_print("\n");
            CHECK(false);
        }
    }
    CHECK(db_open("/dev/fake/screen", OPEN_WRITE | OPEN_CREATE, &db, NULL, 0) == OK);
    CHECK(db_close(db) == OK);
    db = open_db("/dev/fake/empty", OPEN_READ); /* a module without functions */
    CHECK(type_error(db, "") == ERROR_NOT_SUPPORTED && type_error(db, "a") == ERROR_NOT_SUPPORTED);
    CHECK(db_close(db) == OK);
}

static void test_reading(void)
{
    Database *db = open_db("/dev/fake/values", OPEN_READ);
    char text[8] = "before";
    size_t needed = 0;
    int64_t integer = 7;
    double decimal = 7;
    bool boolean = false;
    DbType type = DB_LIST;

    fill(&values, "{\"n\": null, \"t\": true, \"i\": -5, \"d\": 1.5, \"s\": \"abc\", \"l\": [1, [2]],"
                  " \"o\": {\"x/y\": 3}}");
    CHECK(type_is(db, "n", DB_NULL) && type_is(db, "t", DB_BOOL) && type_is(db, "i", DB_INT));
    CHECK(type_is(db, "d", DB_DECIMAL) && type_is(db, "s", DB_TEXT) && type_is(db, "l", DB_LIST));
    CHECK(type_is(db, "o", DB_OBJECT) && type_is(db, "", DB_OBJECT));
    CHECK(db_get_bool(db, "t", &boolean) == OK && boolean);
    CHECK(db_get_int(db, "i", &integer) == OK && integer == -5);
    CHECK(db_get_decimal(db, "d", &decimal) == OK && decimal == 1.5);
    CHECK(db_get_decimal(db, "i", &decimal) == OK && decimal == -5);
    CHECK(int_of(db, "l/1/0") == 2 && int_of(db, "o/x~1y") == 3);

    /* A text that just fits, and one that just doesn't. */
    CHECK(db_get_text(db, "s", text, 3, &needed) == ERROR_BAD_REQUEST && needed == 4);
    CHECK(strcmp(text, "before") == 0);
    CHECK(db_get_text(db, "s", NULL, 0, NULL) == ERROR_BAD_REQUEST);
    CHECK(db_get_text(db, "s", text, 4, NULL) == OK && strcmp(text, "abc") == 0);

    /* Another type, or nothing: the variable stays. */
    integer = 7;
    decimal = 7;
    needed = 9;
    CHECK(db_get_int(db, "d", &integer) == ERROR_WRONG_TYPE);
    CHECK(db_get_int(db, "s", &integer) == ERROR_WRONG_TYPE);
    CHECK(db_get_int(db, "none", &integer) == ERROR_NOT_FOUND && integer == 7);
    CHECK(db_get_decimal(db, "s", &decimal) == ERROR_WRONG_TYPE);
    CHECK(db_get_decimal(db, "none", &decimal) == ERROR_NOT_FOUND && decimal == 7);
    CHECK(db_get_bool(db, "i", &boolean) == ERROR_WRONG_TYPE);
    CHECK(db_get_bool(db, "i/x", &boolean) == ERROR_NOT_FOUND && boolean);
    CHECK(db_get_text(db, "i", text, sizeof text, &needed) == ERROR_WRONG_TYPE);
    CHECK(db_get_text(db, "l", text, sizeof text, &needed) == ERROR_WRONG_TYPE);
    CHECK(db_get_text(db, "none", text, sizeof text, &needed) == ERROR_NOT_FOUND);
    CHECK(strcmp(text, "abc") == 0 && needed == 9);
    CHECK(db_get_type(db, "l/2", &type) == ERROR_NOT_FOUND && type == DB_LIST);
    CHECK(type_error(db, "a//b") == ERROR_BAD_REQUEST && type_error(db, "~") == ERROR_BAD_REQUEST);
    CHECK(type_error(db, "s/~3") == ERROR_BAD_REQUEST && type_error(db, "/") == ERROR_BAD_REQUEST);
    CHECK(type_error(db, "\xff") == ERROR_BAD_REQUEST && type_error(db, NULL) == ERROR_BAD_REQUEST);

    CHECK(db_set_int(db, "i", 1) == ERROR_FILE_READ_ONLY && int_of(db, "i") == -5);
    CHECK(db_set_empty(db, "i", DB_LIST) == ERROR_FILE_READ_ONLY);
    CHECK(db_set_comment(db, "i", "a") == ERROR_FILE_READ_ONLY);
    CHECK(db_remove(db, "i") == ERROR_FILE_READ_ONLY);
    CHECK(db_flush(db) == OK && db_close(db) == OK);

    db = open_db("/dev/fake/fixed", OPEN_WRITE); /* without update */
    CHECK(int_of(db, "width") == 640 && db_set_int(db, "width", 700) == ERROR_FILE_READ_ONLY);
    CHECK(db_close(db) == OK);
}

static void test_setting(void)
{
    Database *db = open_db("/dev/fake/values", OPEN_WRITE);
    int64_t integer;

    fill(&values, "{\"a\": 1, \"o\": {\"x\": {\"y\": 1}, \"z\": 2}, \"l\": [1, 2]}");
    CHECK(db_set_bool(db, "b", true) == OK && db_set_int(db, "o/x/y", 5) == OK);
    CHECK(db_set_decimal(db, "o/d", 0.5) == OK && db_set_text(db, "s", "text") == OK);
    CHECK(db_set_empty(db, "n", DB_LIST) == OK && db_set_empty(db, "n/-", DB_OBJECT) == OK);
    CHECK(db_set_int(db, "n/0/k", 1) == OK && db_set_int(db, "l/-", 3) == OK);
    CHECK(db_set_int(db, "l/-", 4) == OK && db_remove(db, "l/0") == OK);
    CHECK(db_remove(db, "a") == OK);

    /* Who made them sees them; the module doesn't have them. */
    CHECK(int_of(db, "o/x/y") == 5 && int_of(db, "o/z") == 2 && int_of(db, "l/2") == 4);
    CHECK(text_is(db, "s", "text") && int_of(db, "n/0/k") == 1);
    CHECK(type_error(db, "a") == ERROR_NOT_FOUND && type_error(db, "l/3") == ERROR_NOT_FOUND);
    CHECK(has(&values, "{\"a\": 1, \"o\": {\"x\": {\"y\": 1}, \"z\": 2}, \"l\": [1, 2]}"));
    int before = atomic_load(&updates);
    CHECK(db_flush(db) == OK && atomic_load(&updates) == before + 1);
    CHECK(has(&values, "{\"o\": {\"x\": {\"y\": 5}, \"z\": 2, \"d\": 0.5}, \"l\": [2, 3, 4],"
                       " \"b\": true, \"s\": \"text\", \"n\": [{\"k\": 1}]}"));
    CHECK(db_flush(db) == OK && atomic_load(&updates) == before + 1); /* nothing to flush */

    /* Errors that come from the call, and change nothing. */
    CHECK(db_set_int(db, "none/x", 1) == ERROR_NOT_FOUND);
    CHECK(db_set_int(db, "b/x", 1) == ERROR_WRONG_TYPE);
    CHECK(db_set_int(db, "l/9", 1) == ERROR_NOT_FOUND);
    CHECK(db_remove(db, "none") == ERROR_NOT_FOUND && db_remove(db, "l/9") == ERROR_NOT_FOUND);
    CHECK(db_remove(db, "") == ERROR_BAD_REQUEST && db_set_int(db, "a//b", 1) == ERROR_BAD_REQUEST);
    CHECK(db_set_null(db, "b") == ERROR_NOT_SUPPORTED);
    CHECK(db_set_decimal(db, "b", INFINITY) == ERROR_BAD_REQUEST);
    CHECK(db_set_decimal(db, "b", NAN) == ERROR_BAD_REQUEST);
    CHECK(db_set_empty(db, "b", DB_INT) == ERROR_BAD_REQUEST);
    CHECK(db_set_text(db, "b", NULL) == ERROR_BAD_REQUEST);
    CHECK(db_set_text(db, "b", "\xff") == ERROR_BAD_REQUEST);
    CHECK(type_is(db, "b", DB_BOOL));
    /* What a refused call looked at isn't kept. */
    CHECK(db_memory_update(values.db, (DbChange[]){ { .action = DB_SET, .key = "b/x" }, { 0 } })
          == ERROR_WRONG_TYPE);
    CHECK(db_memory_update(values.db, (DbChange[]){ { .action = DB_SET, .key = "b",
                              .value = { .type = DB_INT, .integer = 9 } }, { 0 } }) == OK);
    CHECK(int_of(db, "b") == 9);
    CHECK(db_flush(db) == OK && atomic_load(&updates) == before + 1);

    /* Removed and made again, as something else. */
    CHECK(db_remove(db, "o") == OK && db_set_int(db, "o/z", 1) == ERROR_NOT_FOUND);
    CHECK(db_remove(db, "o") == ERROR_NOT_FOUND && db_set_int(db, "o", 1) == OK);
    CHECK(int_of(db, "o") == 1 && db_remove(db, "o") == OK);
    CHECK(db_get_int(db, "o", &integer) == ERROR_NOT_FOUND);
    CHECK(db_set_empty(db, "o", DB_OBJECT) == OK && db_set_int(db, "o/~2", 3) == OK);
    CHECK(db_close(db) == OK);
    CHECK(has(&values, "{\"l\": [2, 3, 4], \"b\": 9, \"s\": \"text\", \"n\": [{\"k\": 1}],"
                       " \"o\": {\"\": 3}}"));
}

/* The same key again and again: only the last value reaches the module, but a "-" is each time
 * another item. */
static void test_again(void)
{
    Database *db = open_db("/dev/fake/values", OPEN_WRITE);

    fill(&values, "{\"l\": [], \"o\": {}}");
    CHECK(db_set_int(db, "l/-", 1) == OK && db_set_int(db, "l/-", 2) == OK);
    CHECK(db_set_int(db, "l/1", 3) == OK && db_set_int(db, "l/1", 4) == OK);
    CHECK(db_set_int(db, "o/-", 1) == OK && db_set_int(db, "o/-", 2) == OK);
    CHECK(db_set_int(db, "l/2", 5) == OK && db_remove(db, "l/0") == OK);
    CHECK(db_set_int(db, "l/2", 6) == OK && int_of(db, "l/2") == 6 && int_of(db, "l/1") == 5);
    CHECK(db_set_int(db, "x", 1) == OK && db_set_empty(db, "x", DB_LIST) == OK);
    CHECK(db_set_int(db, "x", 2) == OK && db_flush(db) == OK);
    CHECK(has(&values, "{\"l\": [4, 5, 6], \"o\": {\"-\": 2}, \"x\": 2}"));
    CHECK(db_close(db) == OK);
}

/* A root that is a list, or that is itself changed. */
static void test_root(void)
{
    Database *db = open_db("/dev/fake/list", OPEN_WRITE);

    fill(&list, "[1, {\"a\": [2, 3]}, 4]");
    CHECK(type_is(db, "", DB_LIST) && int_of(db, "1/a/1") == 3);
    CHECK(db_remove(db, "0") == OK && int_of(db, "0/a/1") == 3 && int_of(db, "1") == 4);
    CHECK(db_set_int(db, "0/a/-", 5) == OK && db_set_int(db, "-", 6) == OK);
    CHECK(int_of(db, "2") == 6 && type_error(db, "3") == ERROR_NOT_FOUND);
    CHECK(db_flush(db) == OK && has(&list, "[{\"a\": [2, 3, 5]}, 4, 6]"));

    CHECK(db_set_empty(db, "", DB_OBJECT) == OK && type_is(db, "", DB_OBJECT));
    CHECK(type_error(db, "0") == ERROR_NOT_FOUND && db_set_int(db, "a", 1) == OK);
    CHECK(db_remove(db, "a") == OK && type_error(db, "a") == ERROR_NOT_FOUND);
    CHECK(db_set_int(db, "b", 1) == OK && db_flush(db) == OK && has(&list, "{\"b\": 1}"));

    /* After other changes. */
    CHECK(db_set_int(db, "c", 2) == OK && db_set_comment(db, "", "all of it") == OK);
    CHECK(int_of(db, "b") == 1 && int_of(db, "c") == 2 && comment_is(db, "", "all of it"));
    CHECK(db_remove(db, "b") == OK && db_flush(db) == OK && has(&list, "{\"c\": 2}"));
    CHECK(comment_is(db, "", "all of it") && db_set_int(db, "", 7) == OK && int_of(db, "") == 7);
    CHECK(db_set_int(db, "a", 1) == ERROR_WRONG_TYPE && db_close(db) == OK && has(&list, "7"));
}

static void test_comments(void)
{
    Database *db = open_db("/dev/fake/values", OPEN_WRITE);
    char text[8] = "before";
    size_t needed = 0;

    fill(&values, "{\"a\": 1, \"o\": {\"x\": 1}}");
    CHECK(comment_is(db, "a", "") && db_get_comment(db, "none", text, 8, NULL) == ERROR_NOT_FOUND);
    CHECK(db_set_comment(db, "a", "one\ntwo") == OK && db_set_comment(db, "o/x", "in it") == OK);
    CHECK(comment_is(db, "a", "one\ntwo") && comment_is(db, "o/x", "in it"));
    CHECK(int_of(db, "a") == 1 && db_flush(db) == OK && comment_is(db, "a", "one\ntwo"));
    CHECK(db_get_comment(db, "a", text, 7, &needed) == ERROR_BAD_REQUEST && needed == 8);
    CHECK(strcmp(text, "before") == 0);
    CHECK(db_get_comment(db, "a", text, 8, NULL) == OK);

    /* A new value keeps it, also when only another one near it changes. */
    CHECK(db_set_int(db, "a", 2) == OK && comment_is(db, "a", "one\ntwo"));
    CHECK(db_set_int(db, "o/z", 2) == OK && comment_is(db, "o/x", "in it"));
    CHECK(db_set_comment(db, "a", NULL) == OK && comment_is(db, "a", ""));
    CHECK(db_set_comment(db, "a", "\x01") == ERROR_BAD_REQUEST);
    CHECK(db_set_comment(db, "none", "a") == ERROR_NOT_FOUND);
    CHECK(db_close(db) == OK);

    db = open_db("/dev/fake/screen", OPEN_WRITE); /* it keeps none */
    CHECK(comment_is(db, "width", "") && comment_is(db, "name", ""));
    CHECK(db_get_comment(db, "none", text, 8, NULL) == ERROR_NOT_FOUND);
    CHECK(db_get_comment(db, "width", text, 0, &needed) == ERROR_BAD_REQUEST && needed == 1);
    CHECK(db_set_comment(db, "width", "a") == ERROR_NOT_SUPPORTED);
    CHECK(db_set_int(db, "width", 700) == OK && comment_is(db, "width", ""));
    db_abandon(db);
}

static void test_two(void)
{
    Database *one = open_db("/dev/fake/values", OPEN_WRITE);
    Database *other = open_db("/dev/fake/values", OPEN_WRITE);

    fill(&values, "{\"a\": 1, \"b\": 1, \"o\": {\"x\": 1, \"y\": 1}}");
    CHECK(db_set_int(one, "a", 2) == OK && int_of(other, "a") == 1);
    CHECK(db_flush(one) == OK && int_of(other, "a") == 2);
    /* Different keys are both kept, and of the same one the last flush wins. */
    CHECK(db_set_int(one, "a", 3) == OK && db_set_int(other, "b", 4) == OK);
    CHECK(db_set_int(one, "o/x", 5) == OK && db_set_int(other, "o/y", 6) == OK);
    CHECK(db_set_int(one, "c", 7) == OK && db_set_int(other, "c", 8) == OK);
    CHECK(db_flush(other) == OK && int_of(one, "b") == 4 && int_of(one, "o/y") == 1);
    CHECK(db_flush(one) == OK && int_of(one, "o/y") == 6);
    CHECK(has(&values, "{\"a\": 3, \"b\": 4, \"o\": {\"x\": 5, \"y\": 6}, \"c\": 7}"));
    CHECK(db_close(one) == OK && db_close(other) == OK);
}

static void test_refused(void)
{
    Database *db = open_db("/dev/fake/screen", OPEN_WRITE);

    CHECK(db_set_int(db, "width", 800) == OK && db_set_int(db, "height", 9999) == OK);
    CHECK(db_flush(db) == ERROR_BAD_REQUEST);
    CHECK(screen.width == 640 && screen.height == 480);
    CHECK(int_of(db, "width") == 800 && int_of(db, "height") == 9999);
    CHECK(db_flush(db) == ERROR_BAD_REQUEST); /* it is still there */
    CHECK(db_set_int(db, "height", 600) == OK && db_flush(db) == OK);
    CHECK(screen.width == 800 && screen.height == 600);

    CHECK(db_set_text(db, "name", "much longer than it can be") == OK);
    CHECK(db_set_bool(db, "on", false) == OK && db_flush(db) == ERROR_BAD_REQUEST);
    db_undo(db);
    CHECK(text_is(db, "name", "PC") && screen.on);
    CHECK(db_flush(db) == OK);
    CHECK(db_set_text(db, "name", "Nano") == OK && db_set_decimal(db, "scale", 2) == OK);
    CHECK(db_close(db) == OK && strcmp(screen.name, "Nano") == 0 && screen.scale == 2);

    db = open_db("/dev/fake/screen", OPEN_WRITE);
    CHECK(db_set_int(db, "width", 1) == OK && db_close(db) == ERROR_BAD_REQUEST);
    db = open_db("/dev/fake/screen", OPEN_WRITE);
    CHECK(db_set_int(db, "width", 900) == OK);
    db_abandon(db);
    CHECK(screen.width == 800);
    screen = first_screen;
}

/* ---- Folders ---- */

static bool finds(const char *path, ResourceType type)
{
    OpenResource *open;
    Resource *resource;
    bool right = false;

    if (resolver_open(path, OPEN_READ, &open) != OK)
        return false;
    if (resolver_begin(open, &resource) == OK) {
        right = resource->type == type;
        resolver_end(open);
    }
    resolver_close(open);
    return right;
}

static void test_folder(void)
{
    Database *db = open_db("/tmp", OPEN_WRITE), *root;
    bool read_only = false;

    CHECK(type_is(db, "", DB_OBJECT) && type_is(db, "file", DB_OBJECT));
    CHECK(text_is(db, "file/type", "file") && int_of(db, "file/size") == 0);

    CHECK(db_set_empty(db, "music", DB_OBJECT) == OK);
    CHECK(db_set_text(db, "music/type", "folder") == OK);
    CHECK(db_set_empty(db, "link~0", DB_OBJECT) == OK);
    CHECK(db_set_text(db, "link~0/type", "link") == OK);
    CHECK(db_set_text(db, "link~0/to", "/tmp/none") == OK);
    CHECK(db_set_text(db, "link~0/to", "/tmp/music") == OK); /* in the place of the one before */
    CHECK(text_is(db, "link~0/to", "/tmp/music") && !finds("/tmp/music", RESOURCE_FOLDER));
    CHECK(db_flush(db) == OK);
    CHECK(finds("/tmp/music", RESOURCE_FOLDER) && finds("/tmp/link~", RESOURCE_FOLDER));
    CHECK(text_is(db, "link~0/type", "link"));

    CHECK(db_set_empty(db, "music", DB_OBJECT) == OK && db_set_text(db, "music/type", "folder") == OK);
    CHECK(db_flush(db) == ERROR_FILE_EXISTS);
    db_undo(db);

    CHECK(db_set_text(db, "file/date", "2026-12-28T12:34:56Z") == OK);
    CHECK(db_set_bool(db, "file/read_only", true) == OK && db_flush(db) == OK);
    CHECK(text_is(db, "file/date", "2026-12-28T12:34:56.000000Z"));
    CHECK(db_get_bool(db, "file/read_only", &read_only) == OK && read_only);
    CHECK(db_set_int(db, "file/size", 5) == OK && db_flush(db) == ERROR_BAD_REQUEST);
    db_undo(db);
    CHECK(db_remove(db, "file") == OK && type_error(db, "file/type") == ERROR_NOT_FOUND);
    CHECK(db_flush(db) == ERROR_FILE_READ_ONLY);
    db_undo(db);
    CHECK(db_set_bool(db, "file/read_only", false) == OK && db_remove(db, "file") == OK);
    CHECK(db_remove(db, "link~0") == OK && db_flush(db) == OK);
    CHECK(!finds("/tmp/file", RESOURCE_FILE) && !finds("/tmp/link~", RESOURCE_FOLDER));
    CHECK(db_set_empty(db, "", DB_OBJECT) == ERROR_BAD_REQUEST);
    CHECK(db_remove(db, "none") == ERROR_NOT_FOUND);
    CHECK(db_set_comment(db, "music", "a") == ERROR_NOT_SUPPORTED);
    CHECK(db_close(db) == OK);

    /* Folders that have only `list`. */
    root = open_db("/", OPEN_WRITE);
    CHECK(text_is(root, "tmp/type", "folder") && type_is(root, "dev", DB_OBJECT));
    CHECK(type_error(root, "none") == ERROR_NOT_FOUND && type_is(root, "", DB_OBJECT));
    CHECK(db_remove(root, "tmp") == ERROR_FILE_READ_ONLY && db_close(root) == OK);
}

/* One change among many asks only for what it touches. */
static void test_many(void)
{
    enum { MANY = 1000 };
    Database *db = open_db("/tmp/music", OPEN_WRITE);
    char key[32];

    for (int i = 0; i < MANY; i++) {
        snprintf(key, sizeof key, "%d", i);
        CHECK(db_set_empty(db, key, DB_OBJECT) == OK);
        strcat(key, "/type");
        CHECK(db_set_text(db, key, "folder") == OK);
    }
    CHECK(db_flush(db) == OK && finds("/tmp/music/999", RESOURCE_FOLDER));
    CHECK(db_set_bool(db, "500/read_only", true) == OK && db_flush(db) == OK);
    for (int i = 0; i < MANY; i++) {
        snprintf(key, sizeof key, "%d", i);
        CHECK(i == 500 || db_remove(db, key) == OK);
    }
    CHECK(type_error(db, "7") == ERROR_NOT_FOUND && text_is(db, "500/type", "folder"));
    CHECK(db_close(db) == OK && !finds("/tmp/music/999", RESOURCE_FOLDER));
    CHECK(finds("/tmp/music/500", RESOURCE_FOLDER));

    fill(&values, "{}");
    db = open_db("/dev/fake/values", OPEN_WRITE);
    for (int i = 0; i < MANY; i++) {
        snprintf(key, sizeof key, "%d", i);
        CHECK(db_set_empty(db, key, DB_OBJECT) == OK);
        strcat(key, "/x");
        CHECK(db_set_int(db, key, i) == OK);
    }
    CHECK(db_flush(db) == OK);
    atomic_store(&gets, 0);
    CHECK(db_set_int(db, "500/x", 1) == OK && int_of(db, "500/x") == 1);
    CHECK(atomic_load(&gets) <= 4);
    CHECK(db_close(db) == OK && atomic_load(&gets) <= 4);
}

/* ---- A device that goes away ---- */

static atomic_bool removed, flushed;

static void remove_place(void *arg)
{
    resolver_remove(arg);
    atomic_store(&removed, true);
}

static void flush_waiting(void *arg)
{
    CHECK(db_flush(arg) == OK); /* the module took it */
    atomic_store(&flushed, true);
}

static void test_removing(void)
{
    Place *place = resolver_add("gone", open_fake, NULL);
    Database *changed = open_db("/dev/gone/screen", OPEN_WRITE);
    Database *undone = open_db("/dev/gone/screen", OPEN_WRITE);
    Database *same = open_db("/dev/gone/screen", OPEN_WRITE);
    Database *left = open_db("/dev/gone/screen", OPEN_WRITE);
    Database *last = open_db("/dev/gone/screen", OPEN_WRITE);
    char text[8];
    int64_t width = 7;

    CHECK(db_set_int(changed, "width", 700) == OK && db_set_int(undone, "width", 700) == OK);
    CHECK(db_set_int(left, "width", 700) == OK && db_set_int(last, "height", 300) == OK);
    atomic_store(&waits, true);
    CHECK(thread_create("flush", flush_waiting, last, STACK, PRIORITY_NORMAL));
    WAIT_SOON(atomic_load(&waiting));
    CHECK(thread_create("remove", remove_place, place, STACK, PRIORITY_NORMAL));
    WAIT_SOON(db_get_int(same, "width", &width) == ERROR_GONE);
    CHECK(!atomic_load(&removed) && !atomic_load(&flushed));
    atomic_store(&waits, false);
    WAIT_SOON(atomic_load(&removed) && atomic_load(&flushed));
    CHECK(atomic_load(&removed) && atomic_load(&flushed) && screen.height == 300);

    width = 7;
    CHECK(db_get_int(changed, "width", &width) == ERROR_GONE && width == 7);
    CHECK(type_error(same, "") == ERROR_GONE && db_set_int(same, "width", 1) == ERROR_GONE);
    CHECK(db_get_comment(same, "width", text, 8, NULL) == ERROR_GONE);
    CHECK(db_remove(same, "width") == ERROR_GONE);
    CHECK(db_flush(changed) == ERROR_GONE && db_flush(same) == ERROR_GONE);
    CHECK(db_close(changed) == ERROR_GONE);
    db_undo(undone);
    CHECK(db_close(undone) == OK && db_close(same) == OK && db_close(last) == OK);
    db_abandon(left);
    CHECK(screen.width == 640);
    screen = first_screen;
}

/* ---- Memory ---- */

static void change_much(Database *db)
{
    CHECK(db_set_text(db, "s", "a text") == OK && db_set_text(db, "s", "another") == OK);
    CHECK(db_set_int(db, "o/x/y", 1) == OK && db_set_comment(db, "o/x", "a comment") == OK);
    CHECK(db_remove(db, "l") == OK && db_set_int(db, "o/none/y", 1) == ERROR_NOT_FOUND);
    CHECK(db_set_comment(db, "", "all") == OK);
}

static void test_leaks(void)
{
    static const char *const json =
        "{\"o\": {\"x\": {}}, \"l\": [1, 2], \"s\": \"longer than the memory that is there for "
        "short texts, so that it is asked for again\"}";
    size_t before = 0;

    for (int i = 0; i < 100; i++) {
        fill(&values, json);
        for (int ending = 0; ending < 3; ending++) {
            Database *db = open_db("/dev/fake/values", OPEN_WRITE);

            change_much(db);
            if (ending == 0) {
                db_abandon(db);
                continue;
            }
            if (ending == 1)
                db_undo(db);
            CHECK(db_close(db) == OK);
        }
        if (i == 10)
            before = mem_free_size();
    }
    CHECK(mem_free_size() + 4096 > before);
    CHECK(has(&values, "{\"o\": {\"x\": {\"y\": 1}}, \"s\": \"another\"}"));
}

/* ---- Several threads ---- */

#define ROUNDS 100
static atomic_int running;
static Database *shared;

static void change_own(void *arg)
{
    char key[2] = { *(const char *)arg, '\0' };

    for (int i = 1; i <= ROUNDS; i++) {
        Database *db = open_db("/dev/fake/values", OPEN_WRITE);

        CHECK(int_of(db, key) == i - 1);
        CHECK(db_set_int(db, key, i) == OK && int_of(db, key) == i);
        CHECK(db_close(db) == OK);
    }
    atomic_fetch_sub(&running, 1);
}

static void change_shared(void *arg)
{
    char key[2] = { *(const char *)arg, '\0' };

    for (int i = 1; i <= ROUNDS; i++) {
        CHECK(db_set_int(shared, key, i) == OK && int_of(shared, key) == i);
        if (i % 3 == 0)
            CHECK(db_flush(shared) == OK);
    }
    atomic_fetch_sub(&running, 1);
}

static void test_threads(void)
{
    static const char keys[] = "abcdef";

    fill(&values, "{\"a\": 0, \"b\": 0, \"c\": 0, \"d\": 0, \"e\": 0, \"f\": 0}");
    shared = open_db("/dev/fake/values", OPEN_WRITE);
    atomic_store(&running, 6);
    for (int i = 0; i < 6; i++)
        CHECK(thread_create("changer", i < 4 ? change_own : change_shared, (void *)&keys[i], STACK,
                            PRIORITY_NORMAL));
    WAIT_SOON(atomic_load(&running) == 0);
    CHECK(atomic_load(&running) == 0 && db_close(shared) == OK);
    CHECK(has(&values, "{\"a\": 100, \"b\": 100, \"c\": 100, \"d\": 100, \"e\": 100, \"f\": 100}"));
}

/* ---- The action get ---- */

static bool answers(const char *path, const char *key, size_t size, Error expected, const char *text)
{
    Part *part = part_find("resolver");
    char answer[200] = "";
    Error e = part_action_run(part, part_action_find(part, "get"), (const char *[]){ path, key }, 2,
                              answer, size);

    if (e == expected && strcmp(answer, text) == 0)
        return true;
    test_print(answer);
    test_print(error_text(e));
    test_print("\n");
    return false;
}

static void test_action(void)
{
    static const char *const path = "/dev/fake/values";

    fill(&values, "{\"i\": 12, \"t\": true, \"d\": 1.5, \"s\": \"a \\\"b\\\"\\n\", \"l\": [1, 2],"
                  " \"e\": [], \"n\": null, \"u\": \"\\u00e9\\u00e9\\u00e9\\u00e9\"}");
    CHECK(answers(path, "i", 200, OK, "12") && answers(path, "t", 200, OK, "true"));
    CHECK(answers(path, "d", 200, OK, "1.5") && answers(path, "n", 200, OK, "null"));
    CHECK(answers(path, "s", 200, OK, "\"a \\\"b\\\"\\n\"") && answers(path, "l/1", 200, OK, "2"));
    CHECK(answers(path, "l", 200, OK, "list: 0, 1") && answers(path, "e", 200, OK, "list, empty"));
    CHECK(answers(path, "/", 200, OK, "object: i, t, d, s, l, e, n, u"));
    CHECK(answers(path, "", 200, OK, "object: i, t, d, s, l, e, n, u"));
    CHECK(answers(path, "/", 16, OK, "object: i, t..."));
    CHECK(answers(path, "u", 8, OK, "\"\u00e9...")); /* not in the middle of a character */
    CHECK(answers(path, "x", 200, ERROR_NOT_FOUND, ""));
    CHECK(answers("/tmp", "music/type", 200, OK, "\"folder\""));
    CHECK(answers("/tmp", "music", 200, OK, "object: type, date, read_only"));
    CHECK(answers("/dev/fake/stream", "x", 200, ERROR_WRONG_TYPE, ""));
}

void kernel_main(void)
{
    screen = first_screen;
    lock_init(&screen_lock);
    fill(&values, "{}");
    fill(&list, "[]");
    resolver_init();
    ramdisk_init();
    CHECK(resolver_add("fake", open_fake, NULL) != NULL);
    test_open();
    test_reading();
    test_setting();
    test_again();
    test_root();
    test_comments();
    test_two();
    test_refused();
    test_folder();
    test_many();
    test_removing();
    test_leaks();
    test_threads();
    test_action();
    test_end();
}
