/* /shared as a folder: what can be created, what it tells, moving. Not for the board, whose tests have no
 * room for it, since nothing here depends on the platform. */
#include "ipc-things.h"
#include "platform_limits.h"
#include "resolver/folder.h"

/* ---- Creating ---- */

/* The same values, with this one of them first. */
static void put_first(const char *options, int which, char *result)
{
    const char *found = options;

    while (which-- > 0)
        found = strchr(found, ' ') + 1;
    int length = (int)strcspn(found, " ");
    sprintf(result, "%.*s %.*s%s", length, found, (int)(found - options), options,
            found[length] ? found + length + 1 : "");
    length = (int)strlen(result);
    if (result[length - 1] == ' ')
        result[length - 1] = '\0';
}

static void test_wrong_options(Database *shared)
{
    static const char *const wrong[] = {
        "type=block queue=100", "type=block pipe=false", "type=stream size=100",
        "type=stream to=/tmp", "type=database size=100", "type=database readers=one",
        "type=folder keep=true", "type=link to=/tmp size=0", "type=link", "type=stream readers=two",
        "type=stream readers=1", "type=stream pipe=1", "type=stream queue=-1",
        "type=stream queue=1048577", "type=stream queue=4294967312", "type=stream queue='10",
        "type=stream queue=100 message=101", "type=stream keep=true",
        "type=stream pipe=true readers=everyone", "type=stream quue=100", "type=block size=-1",
        "type=block size=true",
    };
    static const char *const marks[] = {
        "executable=true", "read_only=true", "date='2026-12-29T00:00:00Z", "id=1",
    };
    char options[80];

    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        CHECK(create(shared, "x", wrong[i]) == ERROR_BAD_REQUEST);
        if (strchr(wrong[i], ' ')) {
            put_first(wrong[i], 1, options);
            CHECK(create(shared, "x", options) == ERROR_BAD_REQUEST);
        }
    }
    for (size_t i = 0; i < 2 * sizeof marks / sizeof marks[0]; i++) {
        snprintf(options, sizeof options, "type=%s %s", i % 2 ? "stream" : "folder", marks[i / 2]);
        CHECK(create(shared, "x", options) == ERROR_NOT_SUPPORTED);
    }
    CHECK(create(shared, "x", "type=block size=9223372036854775807") == ERROR_NO_MEMORY);
    CHECK(read_value("things") == 0 && look("/shared/x") == ERROR_FILE_NOT_FOUND);
}

/* All of the options of a stream, in every order. */
static void test_orders(Database *shared)
{
    enum { COUNT = 5, ORDERS = 120 };
    char now[80], next[80];

    for (int order = 0; order < ORDERS; order++) {
        strcpy(now, "type=stream readers=everyone keep=true message=50 queue=200");
        /* One after the other goes to the front, before those that went already: every order once. */
        for (int i = COUNT, rest = order; i > 1; rest /= i, i--) {
            put_first(now, COUNT - i + rest % i, next);
            strcpy(now, next);
        }
        CHECK(create(shared, "s", now) == OK);
        CHECK(text_is(shared, "s/readers", "everyone") && bool_is(shared, "s/keep", true) &&
              int_is(shared, "s/message", 50) && int_is(shared, "s/queue", 200) &&
              bool_is(shared, "s/pipe", false));
        CHECK(remove_name(shared, "s") == OK);
    }
}

/* Several in one flush: all, or none. */
static void test_together(Database *shared)
{
    static const char *const block = "type=block size=10";

    CHECK(set_new(shared, "one", "type=stream") == OK && set_new(shared, "two", block) == OK &&
          set_new(shared, "three", "type=stream queue=1 message=2") == OK);
    CHECK(db_flush(shared) == ERROR_BAD_REQUEST);
    db_undo(shared);
    CHECK(read_value("things") == 0);
    CHECK(set_new(shared, "one", "type=stream") == OK && set_new(shared, "two", block) == OK);
    CHECK(look("/shared/one") == ERROR_FILE_NOT_FOUND); /* before the flush */
    CHECK(db_flush(shared) == OK && read_value("things") == 2);

    /* A name in the place of one that goes away. */
    CHECK(db_remove(shared, "one") == OK && set_new(shared, "one", block) == OK);
    CHECK(db_flush(shared) == OK && text_is(shared, "one/type", "block"));
    CHECK(remove_name(shared, "one") == OK && remove_name(shared, "two") == OK);
}

/* ---- What a folder tells ---- */

/* The values of a name, as a program that goes through the folder finds them. */
static Keys *enter(Database *db, const char *name)
{
    Keys *keys = keys_of(db, ""), *inside = NULL;
    DbValue value = { 0 };
    char found[40];

    while (db_keys_next(keys, found, sizeof found, &value) == OK && strcmp(found, name) != 0)
        continue;
    CHECK(strcmp(found, name) == 0 && db_keys_enter(keys, &inside) == OK);
    db_keys_end(keys);
    if (!inside)
        test_end();
    return inside;
}

#define STREAM_VALUES "type date readers pipe keep message queue "

static void test_values(Database *shared)
{
    static const char *const fixed[] = { "s/date", "s/type", "s/queue", "b/size", "d/type", "l/to",
                                         "f/read_only", "s/none" };
    char date[DATE_SIZE];
    int64_t created;

    CHECK(create(shared, "s", "type=stream") == OK);
    CHECK(create(shared, "p", "pipe=true type=stream message=9") == OK);
    CHECK(create(shared, "b", "type=block size=100") == OK);
    CHECK(create(shared, "d", "type=database") == OK);
    CHECK(create(shared, "f", "type=folder") == OK);
    CHECK(create(shared, "l", "type=link to=f") == OK);

    CHECK(lists(keys_of(shared, ""), "s p b d f l "));
    CHECK(lists(keys_of(shared, "s"), STREAM_VALUES) && lists(enter(shared, "s"), STREAM_VALUES));
    CHECK(lists(keys_of(shared, "b"), "type size date ") &&
          lists(enter(shared, "b"), "type size date "));
    CHECK(lists(keys_of(shared, "d"), "type date ") && lists(enter(shared, "d"), "type date "));
    CHECK(lists(enter(shared, "f"), "type date read_only "));
    CHECK(lists(enter(shared, "l"), "type date read_only to "));

    CHECK(text_is(shared, "s/type", "stream") && text_is(shared, "s/readers", "one") &&
          bool_is(shared, "s/pipe", false) && bool_is(shared, "s/keep", false) &&
          int_is(shared, "s/message", 0) && int_is(shared, "s/queue", STREAM_QUEUE_SIZE));
    CHECK(bool_is(shared, "p/pipe", true) && int_is(shared, "p/message", 9));
    CHECK(text_is(shared, "b/type", "block") && text_is(shared, "d/type", "database") &&
          text_is(shared, "l/to", "f"));
    CHECK(db_get_text(shared, "s/date", date, sizeof date, NULL) == OK &&
          folder_date_from_text(date, &created));
    CHECK(type_error(shared, "s/size") == ERROR_NOT_FOUND &&
          type_error(shared, "b/queue") == ERROR_NOT_FOUND &&
          type_error(shared, "s/read_only") == ERROR_NOT_FOUND &&
          type_error(shared, "s/id") == ERROR_NOT_FOUND &&
          type_error(shared, "none") == ERROR_NOT_FOUND);
    CHECK(lists(keys_of(shared, "f"), "type date read_only id device "));
    CHECK(lists(keys_of(shared, "l"), "type date read_only to id device "));
    CHECK(type_error(shared, "f/id") == OK && type_error(shared, "l/device") == OK);

    /* The size is that of now, also for who began to go through it before. */
    Keys *before = enter(shared, "b");
    DbValue value = { 0 };
    char name[8], text[8];
    Block *block = open_block("/shared/b");
    CHECK(block_resize(block, 300) == OK && int_is(shared, "b/size", 300));
    value = (DbValue){ .text = text, .text_size = sizeof text };
    CHECK(db_keys_next(before, name, sizeof name, &value) == OK);
    CHECK(db_keys_next(before, name, sizeof name, &value) == OK && value.integer == 300);
    db_keys_end(before);
    CHECK(block_close(block) == OK);

    for (size_t i = 0; i < sizeof fixed / sizeof fixed[0]; i++) {
        CHECK(db_set_int(shared, fixed[i], 1) == OK && db_flush(shared) == ERROR_NOT_SUPPORTED);
        db_undo(shared);
    }
    CHECK(db_remove(shared, "s/queue") == OK && db_flush(shared) == ERROR_BAD_REQUEST);
    db_undo(shared);
    CHECK(db_set_comment(shared, "s", "mine") == ERROR_NOT_SUPPORTED ||
          db_flush(shared) == ERROR_NOT_SUPPORTED);
    db_undo(shared);

    Details details, same;
    Database *folder = open_db("/shared/f");
    CHECK(db_info(folder, &details) == OK && details.type == RESOURCE_FOLDER && details.id != 0);
    CHECK(int_is(shared, "f/id", (int64_t)details.id) &&
          int_is(shared, "f/device", (int64_t)details.device));
    CHECK(remove_name(shared, "f") == OK);
    CHECK(db_info(folder, &same) == OK && same.id == 0 && same.device == details.device);
    CHECK(create(folder, "x", "type=stream") == ERROR_FILE_NOT_FOUND);
    CHECK(lists(keys_of(folder, ""), "") && db_close(folder) == OK);
    for (const char *n = "spbdl"; *n; n++)
        CHECK(remove_name(shared, (char[]){ *n, '\0' }) == OK);
}

/* ---- Folders and links ---- */

static void test_folders(Database *shared)
{
    CHECK(create(shared, "a", "type=folder") == OK);
    Database *a = open_db("/shared/a");
    CHECK(create(a, "b", "type=folder") == OK);
    Database *b = open_db("/shared/a/b");
    CHECK(create(b, "c", "type=folder") == OK);
    Database *c = open_db("/shared/a/b/c");
    CHECK(create(c, "s", "type=stream") == OK);
    CHECK(look("/shared/a/b/c/s") == OK && read_value("things") == 4);
    CHECK(remove_name(shared, "a") == ERROR_FILE_NOT_EMPTY && remove_name(b, "c") == ERROR_FILE_NOT_EMPTY);

    CHECK(create(shared, "link", "type=link to=a/b/c/s") == OK);
    CHECK(create(shared, "short", "type=link to=/shared/a/b") == OK);
    Stream *writer = open_stream("/shared/link", OPEN_WRITE);
    Stream *reader = open_stream("/shared/short/c/s", OPEN_READ);
    CHECK(write_text(writer, "same") == OK && reads(reader, "same"));
    CHECK(stream_close(writer) == OK && stream_close(reader) == OK);

    Database *tmp = open_db("/tmp");
    CHECK(create(tmp, "to-shared", "type=link to=/shared/link") == OK);
    reader = open_stream("/tmp/to-shared", OPEN_READ);
    CHECK(read_error(reader) == ERROR_TIME_LIMIT && stream_close(reader) == OK);
    CHECK(remove_name(tmp, "to-shared") == OK && db_close(tmp) == OK);

    /* A folder can't go inside itself. */
    CHECK(move_name(shared, "a", b, "x", false) == ERROR_BAD_REQUEST);
    CHECK(move_name(shared, "a", a, "x", false) == ERROR_BAD_REQUEST);
    CHECK(move_name(b, "c", shared, "c", false) == OK && look("/shared/c/s") == OK);
    CHECK(remove_name(c, "s") == OK && remove_name(shared, "c") == OK && remove_name(a, "b") == OK);

    /* Into a folder that the same flush removes. */
    CHECK(create(a, "b", "type=folder") == OK && create(a, "s", "type=stream") == OK);
    CHECK(db_close(b) == OK);
    b = open_db("/shared/a/b");
    CHECK(db_remove(a, "b") == OK && db_move(a, "s", b, "s", false) == OK);
    CHECK(db_flush(a) == ERROR_FILE_NOT_FOUND && look("/shared/a/s") == OK);
    db_undo(a);
    CHECK(remove_name(a, "s") == OK);
    CHECK(remove_name(shared, "a") == OK && remove_name(shared, "link") == OK &&
          remove_name(shared, "short") == OK);
    CHECK(db_close(a) == OK && db_close(b) == OK && db_close(c) == OK);
    CHECK(read_value("things") == 0);
}

/* Each type gets another name while it is open. */
static void test_renaming(Database *shared)
{
    CHECK(create(shared, "s", "type=stream") == OK);
    CHECK(create(shared, "b", "type=block size=4") == OK);
    CHECK(create(shared, "d", "type=database") == OK);
    CHECK(create(shared, "f", "type=folder") == OK);
    CHECK(create(shared, "l", "type=link to=s") == OK);
    Stream *stream = open_stream("/shared/s", OPEN_WRITE), *again;
    Block *block = open_block("/shared/b");
    Database *db = open_db("/shared/d"), *folder = open_db("/shared/f");

    CHECK(move_name(shared, "s", folder, "s2", false) == OK);
    CHECK(move_name(shared, "b", shared, "b2", false) == OK);
    CHECK(move_name(shared, "d", folder, "d2", false) == OK);
    CHECK(move_name(shared, "f", shared, "f2", false) == OK);
    CHECK(move_name(shared, "l", shared, "l2", false) == OK);
    CHECK(look("/shared/s") == ERROR_FILE_NOT_FOUND && look("/shared/f/s2") == ERROR_FILE_NOT_FOUND);
    again = open_stream("/shared/f2/s2", OPEN_READ);
    CHECK(write_text(stream, "moved") == OK && reads(again, "moved"));
    CHECK(block_write(block, 0, "abcd", 4, NULL) == OK && look("/shared/b2") == OK);
    CHECK(db_set_int(db, "x", 1) == OK && db_flush(db) == OK && look("/shared/f2/d2") == OK);
    CHECK(text_is(shared, "l2/to", "s"));
    CHECK(stream_close(stream) == OK && stream_close(again) == OK);

    /* Onto something: only if asked, and only the same type, or a link. */
    CHECK(create(shared, "new", "type=stream") == OK);
    CHECK(move_name(shared, "new", folder, "s2", false) == ERROR_FILE_EXISTS);
    CHECK(move_name(shared, "new", shared, "b2", true) == ERROR_FILE_EXISTS);
    CHECK(move_name(shared, "new", folder, "d2", true) == ERROR_FILE_EXISTS);
    CHECK(move_name(shared, "new", shared, "f2", true) == ERROR_FILE_IS_FOLDER);
    CHECK(move_name(shared, "f2", shared, "new", true) == ERROR_FILE_NOT_FOLDER);
    CHECK(move_name(shared, "new", folder, "s2", true) == OK && look("/shared/new") != OK);
    CHECK(move_name(folder, "s2", shared, "l2", true) == OK && text_is(shared, "l2/type", "stream"));
    CHECK(create(shared, "empty", "type=folder") == OK);
    CHECK(move_name(shared, "empty", shared, "f2", true) == ERROR_FILE_NOT_EMPTY);
    CHECK(move_name(shared, "f2", shared, "empty", true) == OK && look("/shared/empty/d2") == OK);
    CHECK(move_name(shared, "none", shared, "x", true) == ERROR_NOT_FOUND);
    CHECK(remove_name(folder, "d2") == OK && remove_name(shared, "empty") == OK &&
          remove_name(shared, "l2") == OK && remove_name(shared, "b2") == OK);
    CHECK(block_close(block) == OK && db_close(db) == OK && db_close(folder) == OK);
    CHECK(read_value("things") == 0);
}

void kernel_main(void)
{
    resolver_init();
    ramdisk_init();
    ipc_init();
    Database *shared = open_db("/shared");
    size_t before = mem_free_size();
    test_wrong_options(shared);
    test_orders(shared);
    test_together(shared);
    test_values(shared);
    test_folders(shared);
    test_renaming(shared);
    CHECK(mem_free_size() + 1024 > before);
    CHECK(db_close(shared) == OK);
    test_end();
}
