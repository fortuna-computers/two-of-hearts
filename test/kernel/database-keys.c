/* Going through databases and folders, and moves inside them and between them. */
#include "database-values.h"

#include <stdlib.h>

#include "ramdisk.h"

#define STACK 16384

/* ---- The module: two databases, and a folder of another device ---- */

static Values one = VALUES, two = VALUES;

/* A folder of /tmp, and how often it is asked for a value. */
static Resource *many;
static atomic_int asked;

static Error list_many(Resource *resource, const char *inside, Names *names)
{
    (void)resource;
    atomic_fetch_add(&asked, *inside != '\0');
    return many->list(many, inside, names);
}

static Error get_many(Resource *resource, const char *key, DbValue *value)
{
    (void)resource;
    atomic_fetch_add(&asked, 1);
    return many->get(many, key, value);
}

static Error update_many(Resource *resource, const DbChange *changes)
{
    (void)resource;
    return many->update(many, changes);
}

static Resource many_resource = { .type = RESOURCE_FOLDER, .list = list_many, .get = get_many,
                                  .update = update_many };
static Resource plain = { .type = RESOURCE_DATABASE, .list = list_values, .get = get_value };

static Error open_fake(void *instance, const char *inside, unsigned how, Resource **resource)
{
    (void)instance;
    (void)how;
    *resource = strcmp(inside, "one") == 0     ? &one.resource
                : strcmp(inside, "two") == 0   ? &two.resource
                : strcmp(inside, "many") == 0  ? &many_resource
                : strcmp(inside, "plain") == 0 ? &plain : NULL;
    return *resource ? OK : ERROR_FILE_NOT_FOUND;
}

/* ---- Help ---- */

static Keys *start(Database *db, const char *inside)
{
    Keys *keys = NULL;

    CHECK(db_keys_start(db, inside, &keys) == OK && keys);
    if (!keys)
        test_end();
    return keys;
}

static Keys *enter(Keys *keys)
{
    Keys *inside = NULL;

    CHECK(db_keys_enter(keys, &inside) == OK && inside);
    if (!inside)
        test_end();
    return inside;
}

static Error start_error(Database *db, const char *inside)
{
    Keys *keys = (Keys *)&db;
    Error e = db_keys_start(db, inside, &keys);

    CHECK(!keys);
    return e;
}

/* The next one has this name. */
static bool next_is(Keys *keys, const char *name, DbType type)
{
    char found[32] = "", text[32];
    DbValue value = { .text = text, .text_size = sizeof text };
    Error e = db_keys_next(keys, found, sizeof found, &value);

    if (e == OK && strcmp(found, name) == 0 && value.type == type && value.text == text &&
        value.text_size == sizeof text)
        return true;
    test_print("found: ");
    test_print(e == OK ? found : error_text(e));
    test_print("\n");
    return false;
}

static bool next_int(Keys *keys, const char *name, int64_t integer)
{
    char found[32] = "";
    DbValue value = { 0 };

    return db_keys_next(keys, found, sizeof found, &value) == OK && strcmp(found, name) == 0 &&
           value.type == DB_INT && value.integer == integer;
}

static Error next_error(Keys *keys)
{
    DbValue value = { 0 };

    return db_keys_next(keys, NULL, 0, &value);
}

/* All the names, with a space after each. */
static bool names_are(Database *db, const char *inside, const char *expected)
{
    char all[128] = "", name[32], text[32];
    DbValue value = { .text = text, .text_size = sizeof text };
    Keys *keys = start(db, inside);
    Error e;

    while ((e = db_keys_next(keys, name, sizeof name, &value)) == OK) {
        strcat(all, name);
        strcat(all, " ");
    }
    db_keys_end(keys);
    if (e == ERROR_KEYS_END && strcmp(all, expected) == 0)
        return true;
    test_print("found: ");
    test_print(all);
    test_print("\n");
    return false;
}

static void create_file(const char *path)
{
    OpenResource *open;

    CHECK(resolver_open(path, OPEN_WRITE | OPEN_CREATE, &open) == OK);
    resolver_close(open);
}

static void create_folder(Database *db, const char *name)
{
    char key[32];

    snprintf(key, sizeof key, "%s/type", name);
    CHECK(db_set_empty(db, name, DB_OBJECT) == OK && db_set_text(db, key, "folder") == OK);
}

static bool is_there(const char *path)
{
    OpenResource *open;

    if (resolver_open(path, OPEN_READ, &open) != OK)
        return false;
    resolver_close(open);
    return true;
}

/* ---- Going through the values ---- */

static void test_values(void)
{
    Database *db = open_db("/dev/fake/one", OPEN_READ);
    Keys *keys, *inside, *deeper;

    fill(&one, "{\"n\": null, \"t\": true, \"d\": 1.5, \"s\": \"abc\", \"i\": 7, \"e\": {},"
               " \"l\": [1, [2, 3], {\"x/~\": 4}], \"\": 5}");
    keys = start(db, "");
    CHECK(db_keys_enter(keys, &inside) == ERROR_BAD_REQUEST && !inside);
    CHECK(next_is(keys, "n", DB_NULL) && next_is(keys, "t", DB_BOOL));
    CHECK(next_is(keys, "d", DB_DECIMAL) && next_is(keys, "s", DB_TEXT) && next_int(keys, "i", 7));
    CHECK(db_keys_enter(keys, &inside) == ERROR_WRONG_TYPE && !inside);
    CHECK(next_is(keys, "e", DB_OBJECT));
    inside = enter(keys);
    CHECK(next_error(inside) == ERROR_KEYS_END);
    db_keys_end(inside);

    CHECK(next_is(keys, "l", DB_LIST));
    inside = enter(keys);
    CHECK(next_int(keys, "", 5)); /* each has a place of its own */
    CHECK(next_int(inside, "0", 1) && next_is(inside, "1", DB_LIST));
    deeper = enter(inside);
    CHECK(next_int(deeper, "0", 2) && next_int(deeper, "1", 3));
    CHECK(next_error(deeper) == ERROR_KEYS_END && next_error(deeper) == ERROR_KEYS_END);
    db_keys_end(deeper);
    CHECK(next_is(inside, "2", DB_OBJECT));
    deeper = enter(inside);
    db_keys_end(inside);
    CHECK(next_int(deeper, "x/~", 4) && next_error(deeper) == ERROR_KEYS_END);
    db_keys_end(deeper);
    CHECK(next_error(keys) == ERROR_KEYS_END && next_error(keys) == ERROR_KEYS_END);
    db_keys_end(keys);

    keys = start(db, "l/1");
    CHECK(next_int(keys, "0", 2) && next_int(keys, "1", 3) && next_error(keys) == ERROR_KEYS_END);
    db_keys_end(keys);
    CHECK(start_error(db, "s") == ERROR_WRONG_TYPE && start_error(db, "i") == ERROR_WRONG_TYPE);
    CHECK(start_error(db, "none") == ERROR_NOT_FOUND && start_error(db, "l/3") == ERROR_NOT_FOUND);
    CHECK(start_error(db, "a//b") == ERROR_BAD_REQUEST && start_error(db, NULL) == ERROR_BAD_REQUEST);
    CHECK(db_close(db) == OK);

    db = open_db("/dev/fake/one", OPEN_READ);
    fill(&one, "[1, 2]"); /* the root itself */
    CHECK(names_are(db, "", "0 1 "));
    fill(&one, "3");
    CHECK(start_error(db, "") == ERROR_WRONG_TYPE);
    CHECK(db_close(db) == OK);
}

static void test_small_buffers(void)
{
    Database *db = open_db("/dev/fake/one", OPEN_READ);
    char name[8] = "", text[16] = "";
    DbValue value = { .text = text, .text_size = 5 };

    fill(&one, "{\"first\": \"12345\", \"last\": 1}");
    Keys *keys = start(db, "");
    CHECK(db_keys_next(keys, name, 5, &value) == ERROR_BAD_REQUEST);
    CHECK(value.type == DB_NULL && value.text_size == 6 && !name[0]);
    value.text_size = 5;
    CHECK(db_keys_next(keys, name, 6, &value) == ERROR_BAD_REQUEST);
    CHECK(value.type == DB_TEXT && value.text_size == 6 && !name[0]);
    CHECK(db_keys_next(keys, name, 6, &value) == OK && strcmp(name, "first") == 0);
    CHECK(value.type == DB_TEXT && strcmp(text, "12345") == 0 && value.text_size == 6);
    CHECK(db_keys_next(keys, NULL, 0, &value) == OK && value.integer == 1 && value.text == text);
    CHECK(next_error(keys) == ERROR_KEYS_END);
    db_keys_end(keys);
    CHECK(db_close(db) == OK);
}

/* With changes that weren't flushed, and changes by others. */
static void test_changed(void)
{
    Database *db = open_db("/dev/fake/one", OPEN_WRITE);

    fill(&one, "{\"a\": 1, \"b\": {\"x\": 1}, \"c\": 3, \"d\": 4}");
    CHECK(db_set_int(db, "new", 9) == OK && db_remove(db, "a") == OK);
    CHECK(db_set_int(db, "b/y", 2) == OK && db_set_int(db, "c", 30) == OK);
    CHECK(names_are(db, "", "b c d new ") && names_are(db, "b", "x y "));
    CHECK(start_error(db, "a") == ERROR_NOT_FOUND);
    CHECK(db_remove(db, "c") == OK && db_set_int(db, "c", 31) == OK);
    CHECK(names_are(db, "", "b d new c ")); /* as it will be */

    Keys *keys = start(db, "");
    CHECK(next_is(keys, "b", DB_OBJECT));
    Keys *inside = enter(keys);
    CHECK(db_remove(db, "d") == OK && next_int(keys, "new", 9)); /* gone meanwhile */
    CHECK(db_close(db) == OK);
    CHECK(has(&one, "{\"b\": {\"x\": 1, \"y\": 2}, \"new\": 9, \"c\": 31}"));
    CHECK(next_int(keys, "c", 31) && next_error(keys) == ERROR_KEYS_END);
    CHECK(next_int(inside, "x", 1) && next_int(inside, "y", 2));
    CHECK(next_error(inside) == ERROR_KEYS_END);
    db_keys_end(keys);
    db_keys_end(inside);

    /* After the end without a save, what the module has. */
    db = open_db("/dev/fake/one", OPEN_WRITE);
    CHECK(db_set_int(db, "c", 1) == OK);
    keys = start(db, "");
    db_abandon(db);
    CHECK(next_is(keys, "b", DB_OBJECT) && next_int(keys, "new", 9) && next_int(keys, "c", 31));
    db_keys_end(keys);
}

static void test_device_gone(void)
{
    Place *place = resolver_add("gone", open_fake, NULL);
    Database *db = open_db("/dev/gone/two", OPEN_READ);
    Keys *inside;

    fill(&two, "{\"a\": {}, \"b\": 2}");
    Keys *keys = start(db, "");
    CHECK(next_is(keys, "a", DB_OBJECT));
    resolver_remove(place);
    CHECK(next_error(keys) == ERROR_GONE && next_error(keys) == ERROR_GONE);
    CHECK(db_keys_enter(keys, &inside) == ERROR_GONE && !inside);
    CHECK(start_error(db, "") == ERROR_GONE);
    CHECK(db_close(db) == OK && next_error(keys) == ERROR_GONE);
    db_keys_end(keys);
}

/* ---- Folders ---- */

#define FILES 1000

/* The values of what was just given. */
static void check_file(Keys *keys)
{
    char text[32];
    DbValue value = { .text = text, .text_size = sizeof text };
    Keys *inside = enter(keys);

    CHECK(db_keys_next(inside, NULL, 0, &value) == OK && strcmp(text, "file") == 0);
    CHECK(next_int(inside, "size", 0) && next_is(inside, "date", DB_TEXT));
    CHECK(next_is(inside, "executable", DB_BOOL) && next_is(inside, "read_only", DB_BOOL));
    CHECK(next_error(inside) == ERROR_KEYS_END);
    db_keys_end(inside);
}

static void test_large_folder(void)
{
    OpenResource *open;
    Database *tmp = open_db("/tmp", OPEN_WRITE), *db;
    DbValue value = { 0 };
    char path[32], name[32];
    int count = 0;
    static bool seen[FILES];

    create_folder(tmp, "many");
    CHECK(db_close(tmp) == OK);
    for (int i = 0; i < FILES; i++) {
        snprintf(path, sizeof path, "/tmp/many/%d", i);
        create_file(path);
    }
    CHECK(resolver_open("/tmp/many", OPEN_READ, &open) == OK && resolver_begin(open, &many) == OK);
    db = open_db("/dev/fake/many", OPEN_WRITE);
    atomic_store(&asked, 0);
    Keys *keys = start(db, "");
    while (db_keys_next(keys, name, sizeof name, &value) == OK) {
        int number = atoi(name);

        CHECK(value.type == DB_OBJECT && number < FILES && !seen[number]);
        seen[number] = true;
        count++;
        check_file(keys);
    }
    CHECK(count == FILES && atomic_load(&asked) == 0);
    db_keys_end(keys);

    /* Only where a link leads is asked for. */
    CHECK(db_set_empty(db, "a~0b", DB_OBJECT) == OK && db_set_text(db, "a~0b/type", "link") == OK);
    CHECK(db_set_text(db, "a~0b/to", "/tmp/many/1") == OK && db_flush(db) == OK);
    atomic_store(&asked, 0);
    keys = start(db, "");
    do
        CHECK(db_keys_next(keys, name, sizeof name, &value) == OK);
    while (strcmp(name, "a~b") != 0 && name[0]);
    Keys *inside = enter(keys);
    CHECK(next_is(inside, "type", DB_TEXT) && next_is(inside, "date", DB_TEXT));
    CHECK(next_is(inside, "read_only", DB_BOOL) && atomic_load(&asked) == 0);
    CHECK(next_is(inside, "to", DB_TEXT) && atomic_load(&asked) == 1);
    CHECK(next_error(inside) == ERROR_KEYS_END);
    db_keys_end(inside);
    db_keys_end(keys);
    CHECK(db_close(db) == OK);
    resolver_end(open); /* it stays open, for the later tests */
}

static void test_folder(void)
{
    Database *tmp = open_db("/tmp", OPEN_WRITE), *db;
    bool boolean;

    create_folder(tmp, "a");
    CHECK(db_flush(tmp) == OK);
    create_file("/tmp/a/1");
    create_file("/tmp/a/2");
    create_file("/tmp/a/3");
    db = open_db("/tmp/a", OPEN_WRITE);
    CHECK(names_are(db, "", "1 2 3 ") && names_are(db, "1", "type size date executable read_only id device "));
    CHECK(start_error(db, "1/size") == ERROR_WRONG_TYPE && start_error(db, "4") == ERROR_NOT_FOUND);

    /* What was changed here is seen, also after the names were taken. */
    Keys *keys = start(db, ""), *inside;
    create_folder(db, "0");
    CHECK(db_set_bool(db, "2/executable", true) == OK && db_remove(db, "1") == OK);
    CHECK(names_are(db, "", "2 3 0 "));
    CHECK(next_is(keys, "2", DB_OBJECT));
    inside = enter(keys);
    for (int i = 0; i < 4; i++) {
        DbValue value = { 0 };

        value.text = (char[32]){ 0 };
        value.text_size = 32;
        CHECK(db_keys_next(inside, NULL, 0, &value) == OK);
        boolean = value.boolean;
    }
    CHECK(boolean);
    db_keys_end(inside);
    CHECK(db_close(db) == OK && next_is(keys, "3", DB_OBJECT));
    CHECK(next_error(keys) == ERROR_KEYS_END);
    db_keys_end(keys);
    CHECK(names_are(tmp, "a", "type date read_only id device ") && db_close(tmp) == OK);

    /* Changed by others meanwhile. What was removed may still come. */
    tmp = open_db("/tmp", OPEN_WRITE);
    db = open_db("/tmp/a", OPEN_WRITE);
    keys = start(db, "");
    CHECK(next_is(keys, "2", DB_OBJECT));
    create_file("/tmp/a/4");
    Database *other = open_db("/tmp/a", OPEN_WRITE);
    CHECK(db_remove(other, "3") == OK && db_remove(other, "2") == OK && db_close(other) == OK);
    db_keys_end(enter(keys));
    while (next_error(keys) == OK)
        ;
    CHECK(next_error(keys) == ERROR_KEYS_END && names_are(db, "", "0 4 "));
    db_keys_end(keys);
    CHECK(db_close(db) == OK && db_close(tmp) == OK);

    /* A folder that has only `list`. */
    db = open_db("/", OPEN_READ);
    CHECK(names_are(db, "", "bin dev home lib tmp ") && names_are(db, "tmp", "type date read_only "));
    CHECK(db_close(db) == OK);
}

/* ---- One name in a folder ---- */

/* Each value that the list gives is the one that its key has. Returns how many they are. */
static int same_as_by_key(Database *db, const char *name)
{
    char field[32], key[64], text[64], text2[64];
    DbValue value = { .text = text, .text_size = sizeof text }, by_key;
    Keys *keys = start(db, name);
    int count = 0;

    while (db_keys_next(keys, field, sizeof field, &value) == OK) {
        snprintf(key, sizeof key, "%s/%s", name, field);
        CHECK(type_is(db, key, value.type));
        by_key = (DbValue){ 0 };
        if (value.type == DB_TEXT)
            CHECK(db_get_text(db, key, text2, sizeof text2, NULL) == OK && strcmp(text, text2) == 0);
        else if (value.type == DB_INT)
            CHECK(db_get_int(db, key, &by_key.integer) == OK && by_key.integer == value.integer);
        else
            CHECK(db_get_bool(db, key, &by_key.boolean) == OK && by_key.boolean == value.boolean);
        count++;
    }
    db_keys_end(keys);
    return count;
}

/* A search for each start, and one more for where a link leads. */
static void test_one_search(void)
{
    Database *db = open_db("/dev/fake/many", OPEN_WRITE);

    CHECK(db_set_empty(db, "link", DB_OBJECT) == OK && db_set_text(db, "link/type", "link") == OK);
    CHECK(db_set_text(db, "link/to", "/tmp/many/1") == OK && db_flush(db) == OK);
    atomic_store(&asked, 0);
    CHECK(names_are(db, "7", "type size date executable read_only id device ") && atomic_load(&asked) == 1);
    CHECK(names_are(db, "link", "type date read_only to id device ") && atomic_load(&asked) == 3);
    CHECK(start_error(db, "none") == ERROR_NOT_FOUND && atomic_load(&asked) == 4);
    CHECK(start_error(db, "7/size") == ERROR_WRONG_TYPE && start_error(db, "7/none") == ERROR_NOT_FOUND);
    CHECK(start_error(db, "7/") != OK && start_error(db, "a~b") == ERROR_BAD_REQUEST);
    CHECK(start_error(db, NULL) == ERROR_BAD_REQUEST);
    CHECK(same_as_by_key(db, "7") == 7 && same_as_by_key(db, "link") == 6);
    CHECK(db_remove(db, "link") == OK && db_close(db) == OK);
}

/* The list has what was there at its start. */
static void test_one_changes(void)
{
    Database *tmp = open_db("/tmp", OPEN_WRITE), *other = open_db("/tmp", OPEN_WRITE);
    DbValue value = { 0 };
    char name[32], text[32];
    int count = 0;

    create_file("/tmp/one");
    create_file("/tmp/id"); /* as a name it is like any other */
    CHECK(names_are(tmp, "id", "type size date executable read_only id device "));

    /* Not flushed: without what only the module knows. */
    CHECK(db_set_bool(tmp, "one/executable", true) == OK);
    CHECK(names_are(tmp, "one", "type size date executable read_only ") && same_as_by_key(tmp, "one") == 5);
    CHECK(names_are(tmp, "id", "type size date executable read_only id device "));
    CHECK(db_flush(tmp) == OK);
    CHECK(names_are(tmp, "one", "type size date executable read_only id device "));

    /* Changed here in the middle, and not flushed. */
    Keys *keys = start(tmp, "one");
    CHECK(next_is(keys, "type", DB_TEXT) && db_set_bool(tmp, "one/executable", false) == OK);
    CHECK(next_int(keys, "size", 0) && next_is(keys, "date", DB_TEXT));
    CHECK(db_keys_next(keys, name, sizeof name, &value) == OK && !value.boolean);
    CHECK(next_is(keys, "read_only", DB_BOOL) && next_error(keys) == ERROR_KEYS_END);
    db_keys_end(keys);
    db_undo(tmp);

    /* Removed by another in the middle. */
    keys = start(tmp, "one");
    CHECK(next_is(keys, "type", DB_TEXT));
    CHECK(db_remove(other, "one") == OK && db_flush(other) == OK);
    value = (DbValue){ .text = text, .text_size = sizeof text };
    while (db_keys_next(keys, NULL, 0, &value) == OK)
        count++;
    CHECK(count == 6 && next_error(keys) == ERROR_KEYS_END);
    db_keys_end(keys);
    CHECK(start_error(tmp, "one") == ERROR_NOT_FOUND);
    CHECK(db_remove(tmp, "one") == ERROR_NOT_FOUND && db_remove(tmp, "id") == OK);
    CHECK(db_close(tmp) == OK && db_close(other) == OK);

    /* What has no `id`. */
    Database *db = open_db("/", OPEN_READ);
    CHECK(names_are(db, "dev", "type date read_only ") && names_are(db, "bin", "type date read_only to "));
    CHECK(db_close(db) == OK);
    db = open_db("/dev", OPEN_READ);
    CHECK(names_are(db, "fake", "type date read_only ") && start_error(db, "none") == ERROR_NOT_FOUND);
    CHECK(db_close(db) == OK);
}

/* ---- Moves in one database ---- */

static void test_move(void)
{
    Database *db = open_db("/dev/fake/one", OPEN_WRITE), *other = open_db("/dev/fake/one", OPEN_WRITE);

    fill(&one, "{\"a\": 1, \"b\": {\"x\": {\"y\": 1}}, \"c\": 3, \"l\": [1, 2]}");
    CHECK(db_set_comment(db, "b/x", "of x") == OK && db_flush(db) == OK);
    CHECK(db_move(db, "a", db, "d", false) == OK && int_of(db, "d") == 1);
    CHECK(type_error(db, "a") == ERROR_NOT_FOUND && names_are(db, "", "b c l d "));
    CHECK(db_move(db, "b/x", db, "x", false) == OK && comment_is(db, "x", "of x"));
    CHECK(db_move(db, "c", db, "d", false) == ERROR_FILE_EXISTS && int_of(db, "c") == 3);
    CHECK(db_move(db, "c", db, "d", true) == OK && int_of(db, "d") == 3);
    CHECK(db_move(db, "l/1", db, "l/0", false) == OK && int_of(db, "l/0") == 2);
    CHECK(db_move(db, "d", db, "l/-", false) == OK && int_of(db, "l/2") == 3);
    CHECK(db_move(db, "x", db, "x", false) == OK && int_of(db, "x/y") == 1);

    CHECK(db_move(db, "none", db, "z", false) == ERROR_NOT_FOUND);
    CHECK(db_move(db, "none", db, "none", false) == ERROR_NOT_FOUND);
    CHECK(db_move(db, "x", db, "x/y/z", false) == ERROR_BAD_REQUEST);
    CHECK(db_move(db, "x", db, "none/y", false) == ERROR_NOT_FOUND);
    CHECK(db_move(db, "", db, "z", false) == ERROR_BAD_REQUEST);
    CHECK(db_move(db, "x", db, "", false) == ERROR_BAD_REQUEST);
    CHECK(db_move(db, "x", db, "z//z", false) == ERROR_BAD_REQUEST);
    CHECK(db_move(db, NULL, db, "z", false) == ERROR_BAD_REQUEST);
    CHECK(db_move(db, "x", db, NULL, false) == ERROR_BAD_REQUEST);

    /* Opened twice it is the same database: one update. */
    int before = atomic_load(&updates);
    CHECK(db_move(db, "x", other, "z", false) == OK && int_of(db, "z/y") == 1);
    CHECK(type_error(other, "z") == ERROR_NOT_FOUND);
    CHECK(db_flush(db) == OK && atomic_load(&updates) == before + 1);
    CHECK(has(&one, "{\"b\": {}, \"l\": [2, 1, 3], \"z\": {\"y\": 1}}"));
    CHECK(int_of(other, "z/y") == 1 && comment_is(other, "z", "of x"));

    /* What another did in between is found at the flush. */
    CHECK(db_move(db, "b", db, "n", false) == OK && db_set_int(other, "n", 1) == OK);
    CHECK(db_flush(other) == OK && db_flush(db) == ERROR_FILE_EXISTS);
    db_undo(db);
    CHECK(type_is(db, "b", DB_OBJECT) && int_of(db, "n") == 1);
    CHECK(db_close(db) == OK && db_close(other) == OK);

    db = open_db("/dev/fake/one", OPEN_READ);
    other = open_db("/dev/fake/one", OPEN_WRITE);
    CHECK(db_move(db, "b", other, "q", false) == ERROR_FILE_READ_ONLY);
    CHECK(db_move(other, "b", db, "q", false) == ERROR_FILE_READ_ONLY);
    CHECK(db_close(db) == OK && db_close(other) == OK);
}

/* ---- Moves of files ---- */

static void test_move_files(void)
{
    Database *tmp = open_db("/tmp", OPEN_WRITE), *from, *to, *other;

    create_folder(tmp, "from");
    create_folder(tmp, "to");
    CHECK(db_flush(tmp) == OK);
    create_file("/tmp/from/1");
    create_file("/tmp/from/2");
    create_file("/tmp/from/3");
    create_file("/tmp/to/2");
    from = open_db("/tmp/from", OPEN_WRITE);

    CHECK(db_move(from, "1", from, "one", false) == OK && names_are(from, "", "2 3 one "));
    CHECK(int_of(from, "one/size") == 0 && is_there("/tmp/from/1"));
    CHECK(db_set_bool(from, "one/executable", true) == OK && db_flush(from) == OK);
    CHECK(is_there("/tmp/from/one") && !is_there("/tmp/from/1"));

    /* A name that exists is an error of the flush. */
    CHECK(db_move(from, "2", from, "3", false) == OK && db_flush(from) == ERROR_FILE_EXISTS);
    db_undo(from);
    CHECK(db_move(from, "2", from, "3", true) == OK && db_flush(from) == OK);
    CHECK(names_are(from, "", "3 one ") || names_are(from, "", "one 3 "));

    /* To another folder, which can be closed first. */
    create_file("/tmp/from/2");
    to = open_db("/tmp/to", OPEN_WRITE);
    CHECK(db_move(from, "one", to, "1", false) == OK && db_move(from, "3", to, "3", false) == OK);
    CHECK(type_error(from, "one") == ERROR_NOT_FOUND && type_error(to, "1") == ERROR_NOT_FOUND);
    CHECK(db_close(to) == OK && db_flush(from) == OK);
    CHECK(is_there("/tmp/to/1") && is_there("/tmp/to/3") && !is_there("/tmp/from/one"));
    to = open_db("/tmp/to", OPEN_WRITE);
    CHECK(db_move(from, "2", to, "2", false) == OK && db_flush(from) == ERROR_FILE_EXISTS);
    CHECK(is_there("/tmp/from/2"));
    db_undo(from);
    CHECK(names_are(from, "", "2 ") && db_move(from, "2", to, "2", true) == OK);

    /* A folder made just before, and into two folders at once. */
    create_folder(from, "new");
    CHECK(db_move(from, "new", tmp, "new", false) == OK && db_close(from) == OK);
    CHECK(is_there("/tmp/new") && is_there("/tmp/to/2") && !is_there("/tmp/from/2"));

    /* The folder that it goes to is removed first. */
    CHECK(db_move(tmp, "new", to, "new", false) == OK);
    db_undo(tmp);
    from = open_db("/tmp/new", OPEN_WRITE);
    create_file("/tmp/new/x");
    other = open_db("/tmp/from", OPEN_WRITE);
    CHECK(db_move(from, "x", other, "x", false) == OK && db_close(other) == OK);
    CHECK(db_remove(tmp, "from") == OK && db_flush(tmp) == OK);
    CHECK(db_flush(from) == ERROR_FILE_NOT_FOUND && is_there("/tmp/new/x"));
    db_abandon(from);

    /* Another device, or something else than a folder. */
    from = open_db("/dev/fake/many", OPEN_WRITE);
    CHECK(db_move(to, "2", from, "x", false) == ERROR_NOT_SUPPORTED);
    other = open_db("/dev/fake/one", OPEN_WRITE);
    CHECK(db_move(to, "2", other, "x", false) == ERROR_NOT_SUPPORTED);
    CHECK(db_move(other, "l", to, "x", false) == ERROR_NOT_SUPPORTED);
    CHECK(is_there("/tmp/to/2") && names_are(to, "", "1 3 2 "));
    CHECK(db_close(from) == OK && db_close(other) == OK && db_close(to) == OK && db_close(tmp) == OK);
}

/* ---- Moves between two databases ---- */

static void test_move_between(void)
{
    Database *from = open_db("/dev/fake/one", OPEN_WRITE), *to = open_db("/dev/fake/two", OPEN_WRITE);

    fill(&one, "{\"a\": {\"x\": [1, {\"y\": 2}], \"n/m\": null}, \"b\": \"text\", \"c\": 3, \"d\": 4}");
    fill(&two, "{\"old\": 1, \"l\": [0]}");
    CHECK(db_set_comment(from, "a", "of a") == OK && db_set_comment(from, "a/x", "of x") == OK);
    CHECK(db_set_comment(to, "old", "of old") == OK && db_flush(to) == OK);
    CHECK(db_move(from, "a", to, "new", false) == OK && db_move(from, "a/x", to, "z", false)
          == ERROR_NOT_FOUND);
    CHECK(db_move(from, "b", to, "old", true) == OK && db_move(from, "c", to, "l/-", false) == OK);
    CHECK(names_are(from, "", "d ") && names_are(to, "", "old l "));
    CHECK(db_flush(from) == OK && has(&one, "{\"d\": 4}"));
    CHECK(has(&two, "{\"old\": \"text\", \"l\": [0, 3], \"new\": {\"x\": [1, {\"y\": 2}],"
                    " \"n/m\": null}}"));
    CHECK(comment_is(to, "new", "of a") && comment_is(to, "new/x", "of x"));
    CHECK(comment_is(to, "old", ""));

    /* With what is inside it, at the end of a list. */
    CHECK(db_set_empty(from, "o", DB_OBJECT) == OK && db_set_int(from, "o/k", 1) == OK);
    CHECK(db_set_comment(from, "o", "of o") == OK && db_move(from, "o", to, "l/-", false) == OK);
    CHECK(db_flush(from) == OK && int_of(to, "l/2/k") == 1 && comment_is(to, "l/2", "of o"));
    CHECK(has(&one, "{\"d\": 4}"));

    /* What is wrong there is found at the flush. */
    CHECK(db_move(from, "d", to, "old", false) == OK && db_flush(from) == ERROR_FILE_EXISTS);
    db_undo(from);
    CHECK(db_move(from, "d", to, "none/x", false) == OK && db_flush(from) == ERROR_NOT_FOUND);
    db_undo(from);
    CHECK(int_of(from, "d") == 4 && db_move(from, "", to, "x", false) == ERROR_BAD_REQUEST);
    CHECK(db_move(from, "none", to, "x", false) == ERROR_NOT_FOUND);
    CHECK(db_move(from, "d", to, "", false) == ERROR_BAD_REQUEST);

    /* The other one refuses: nothing happened, and another flush tries again. */
    two.refuse = ERROR_FILE_NO_SPACE;
    CHECK(db_move(from, "d", to, "d", false) == OK && db_flush(from) == ERROR_FILE_NO_SPACE);
    CHECK(has(&one, "{\"d\": 4}") && type_error(from, "d") == ERROR_NOT_FOUND);
    two.refuse = OK;
    one.refuse = ERROR_FILE_NO_SPACE; /* and now this one: it is in both */
    CHECK(db_flush(from) == ERROR_FILE_NO_SPACE && int_of(to, "d") == 4 && has(&one, "{\"d\": 4}"));
    CHECK(db_flush(from) == ERROR_FILE_NO_SPACE); /* not sent again, which would be an error */
    one.refuse = OK;
    CHECK(db_flush(from) == OK && has(&one, "{}") && int_of(to, "d") == 4);

    /* Back, and to where there are no comments. */
    CHECK(db_move(to, "d", from, "d", false) == OK && db_close(to) == OK && int_of(from, "d") == 4);
    to = open_db("/dev/fake/plain", OPEN_WRITE);
    CHECK(db_move(from, "d", to, "d", false) == ERROR_FILE_READ_ONLY);
    CHECK(db_close(to) == OK && db_close(from) == OK);
}

/* The device of the other database goes away. */
static void test_move_gone(void)
{
    Place *place = resolver_add("gone", open_fake, NULL);
    Database *from = open_db("/dev/fake/one", OPEN_WRITE), *to = open_db("/dev/gone/two", OPEN_WRITE);

    fill(&one, "{\"a\": 1}");
    CHECK(db_move(from, "a", to, "a1", false) == OK);
    resolver_remove(place);
    CHECK(db_flush(from) == ERROR_GONE && db_move(from, "a", to, "a", false) == ERROR_GONE);
    CHECK(db_close(to) == OK);
    db_undo(from);
    CHECK(int_of(from, "a") == 1 && db_close(from) == OK && has(&one, "{\"a\": 1}"));
}

/* ---- Memory ---- */

static void test_leaks(void)
{
    size_t before = 0;

    for (int i = 0; i < 100; i++) {
        Database *from = open_db("/dev/fake/one", OPEN_WRITE);
        Database *to = open_db("/dev/fake/two", OPEN_WRITE);

        fill(&one, "{\"a\": {\"x\": [1, 2]}, \"b\": \"text\"}");
        fill(&two, "{}");
        Keys *keys = start(from, "");
        CHECK(next_is(keys, "a", DB_OBJECT));
        Keys *inside = enter(keys);
        CHECK(next_is(inside, "x", DB_LIST));
        CHECK(db_move(from, "a", to, "a", false) == OK && db_move(from, "b", from, "c", false) == OK);
        CHECK(db_move(from, "none", to, "a", false) == ERROR_NOT_FOUND);
        if (i % 3 == 0)
            db_undo(from);
        CHECK(db_close(to) == OK);
        if (i % 3 == 1)
            db_abandon(from);
        else
            CHECK(db_close(from) == OK);
        db_keys_end(inside);
        db_keys_end(keys);
        if (i == 10)
            before = mem_free_size();
    }
    CHECK(mem_free_size() + 4096 > before);
}

/* ---- Several threads ---- */

#define ROUNDS 1000
static atomic_int running, taken[ROUNDS];
static Keys *shared;

static void take(void *arg)
{
    DbValue value = { 0 };

    (void)arg;
    while (db_keys_next(shared, NULL, 0, &value) == OK)
        atomic_fetch_add(&taken[value.integer], 1);
    atomic_fetch_sub(&running, 1);
}

static void test_shared_keys(void)
{
    Database *db = open_db("/dev/fake/one", OPEN_WRITE);
    char key[16];

    fill(&one, "{}");
    for (int i = 0; i < ROUNDS; i++) {
        snprintf(key, sizeof key, "%d", i);
        CHECK(db_set_int(db, key, i) == OK);
    }
    CHECK(db_flush(db) == OK);
    shared = start(db, "");
    CHECK(db_close(db) == OK);
    atomic_store(&running, 2);
    CHECK(thread_create("take", take, NULL, STACK, PRIORITY_NORMAL));
    CHECK(thread_create("take", take, NULL, STACK, PRIORITY_NORMAL));
    WAIT_SOON(atomic_load(&running) == 0);
    CHECK(atomic_load(&running) == 0);
    for (int i = 0; i < ROUNDS; i++)
        CHECK(atomic_load(&taken[i]) == 1);
    db_keys_end(shared);
}

/* Moves a value of its own to the other database and back, in the direction opposite to the other
 * thread. */
static void move_around(void *arg)
{
    const char *key = arg;
    bool forth = *key == 'a';

    for (int i = 0; i < ROUNDS; i++, forth = !forth) {
        Database *from = open_db(forth ? "/dev/fake/one" : "/dev/fake/two", OPEN_WRITE);
        Database *to = open_db(forth ? "/dev/fake/two" : "/dev/fake/one", OPEN_WRITE);

        CHECK(db_move(from, key, to, key, false) == OK);
        CHECK(db_close(to) == OK && db_close(from) == OK);
    }
    atomic_fetch_sub(&running, 1);
}

static void test_opposite(void)
{
    fill(&one, "{\"a\": 1}");
    fill(&two, "{\"b\": 2}");
    atomic_store(&running, 2);
    CHECK(thread_create("move", move_around, "a", STACK, PRIORITY_NORMAL));
    CHECK(thread_create("move", move_around, "b", STACK, PRIORITY_NORMAL));
    WAIT_SOON(atomic_load(&running) == 0);
    CHECK(atomic_load(&running) == 0);
    CHECK(has(&one, "{\"a\": 1}") && has(&two, "{\"b\": 2}"));
}

void kernel_main(void)
{
    fill(&one, "{}");
    fill(&two, "{}");
    resolver_init();
    ramdisk_init();
    CHECK(resolver_add("fake", open_fake, NULL) != NULL);
    test_values();
    test_small_buffers();
    test_changed();
    test_device_gone();
    test_large_folder();
    test_folder();
    test_one_search();
    test_one_changes();
    test_move();
    test_move_files();
    test_move_between();
    test_move_gone();
    test_leaks();
    test_shared_keys();
    test_opposite();
    test_end();
}
