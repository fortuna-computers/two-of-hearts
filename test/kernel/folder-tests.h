/* The tests of a folder as a database: its values, and the changes of `update`. For any module that
 * has files. */
#ifndef FOLDER_TESTS_H
#define FOLDER_TESTS_H

#include "resource-files.h"

static Resource *db; /* the folder "db", while its tests run */

static inline bool text_is(const char *key, const char *expected)
{
    char text[40];
    DbValue value = { .text = text, .text_size = sizeof text };

    return db->get(db, key, &value) == OK && value.type == DB_TEXT &&
           strcmp(text, expected) == 0 && value.text_size == strlen(expected) + 1;
}

static inline DbChange set_text(const char *key, const char *text)
{
    return (DbChange){ .action = DB_SET, .key = key,
                       .value = { .type = DB_TEXT, .text = (char *)text } };
}

static inline DbChange set_empty(const char *key)
{
    return (DbChange){ .action = DB_SET, .key = key, .value.type = DB_OBJECT };
}

static inline DbChange set_bool(const char *key, bool boolean)
{
    return (DbChange){ .action = DB_SET, .key = key,
                       .value = { .type = DB_BOOL, .boolean = boolean } };
}

#define UPDATE(...) db->update(db, (DbChange[]){ __VA_ARGS__, { 0 } })

static inline void folder_test_values(FileTree *v)
{
    char small[3] = "";
    DbValue value = { .text = small, .text_size = sizeof small };

    tree_put(v, "db/a~b", "12345");
    CHECK(text_is("a~0b/type", "file") && text_is("link/type", "link") && text_is("link/to", "x"));
    CHECK(db->get(db, "a~0b/size", &value) == OK && value.type == DB_INT &&
          value.integer == 5);
    CHECK(db->get(db, "a~0b", &value) == OK && value.type == DB_OBJECT);
    CHECK(db->get(db, "none", &value) == ERROR_NOT_FOUND);
    CHECK(db->get(db, "a~0b/to", &value) == ERROR_NOT_FOUND);
    CHECK(db->get(db, "link/size", &value) == ERROR_NOT_FOUND);
    CHECK(db->get(db, "a~0b/size/x", &value) == ERROR_NOT_FOUND);
    CHECK(db->get(db, "a~b", &value) == ERROR_FILE_BAD_NAME);
    /* A text that doesn't fit says how much it needs. */
    value.text_size = sizeof small;
    CHECK(db->get(db, "link/type", &value) == ERROR_BAD_REQUEST && value.text_size == 5);

    CHECK(UPDATE(set_text("a~0b/date", "2024-02-29T23:59:58Z")) == OK);
    CHECK(text_is("a~0b/date", "2024-02-29T23:59:58.000000Z"));
    CHECK(UPDATE(set_text("a~0b/date", "2023-02-29T00:00:00Z")) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(set_text("a~0b/date", "yesterday")) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(set_text("a~0b/size", "1")) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(set_text("a~0b/executable", "true")) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(set_bool("none/executable", true)) == ERROR_FILE_NOT_FOUND);
}

/* What several changes together do, and that one bad change leaves all as it was. */
static inline void folder_test_updates(void)
{
    DbValue value = { 0 };

    CHECK(UPDATE(set_empty("new"), set_text("new/type", "folder"), set_empty("other"),
                 set_text("other/to", "/sd"), set_text("other/type", "link"),
                 set_bool("a~0b/executable", true), set_bool("a~0b/read_only", true)) == OK);
    CHECK(text_is("new/type", "folder") && text_is("other/to", "/sd"));
    CHECK(db->get(db, "a~0b/executable", &value) == OK && value.boolean);
    CHECK(db->get(db, "a~0b/read_only", &value) == OK && value.boolean);

    CHECK(UPDATE({ .action = DB_REMOVE, .key = "new" }, set_text("other/size", "1")) ==
          ERROR_BAD_REQUEST);
    CHECK(UPDATE({ .action = DB_REMOVE, .key = "new" }, { .action = DB_REMOVE, .key = "none" }) ==
          ERROR_FILE_NOT_FOUND);
    CHECK(UPDATE({ .action = DB_REMOVE, .key = "new" }, { .action = DB_REMOVE, .key = "a~0b" }) ==
          ERROR_FILE_READ_ONLY);
    CHECK(text_is("new/type", "folder"));

    CHECK(UPDATE(set_empty("new"), set_text("new/type", "folder")) == ERROR_FILE_EXISTS);
    CHECK(UPDATE(set_empty("x")) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(set_empty("x"), set_text("x/type", "link")) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(set_empty("x"), set_text("x/type", "file")) == ERROR_NOT_SUPPORTED);
    /* Those are only for memory, and this is known before the first change. */
    CHECK(UPDATE(set_empty("x"), set_text("x/type", "stream")) == ERROR_NOT_SUPPORTED);
    CHECK(UPDATE(set_empty("x"), set_text("x/type", "block")) == ERROR_NOT_SUPPORTED);
    CHECK(UPDATE(set_empty("x"), set_text("x/type", "database")) == ERROR_NOT_SUPPORTED);
    CHECK(UPDATE({ .action = DB_REMOVE, .key = "new" }, set_empty("new"),
                 set_text("new/type", "stream")) == ERROR_NOT_SUPPORTED);
    CHECK(text_is("new/type", "folder"));

    /* A removed name can be used again, and what was created can be moved. */
    CHECK(UPDATE({ .action = DB_REMOVE, .key = "new" }, set_empty("new"),
                 set_text("new/type", "link"), set_text("new/to", "y"),
                 { .action = DB_MOVE, .key = "new", .to = db, .new_key = "moved" }) == OK);
    CHECK(text_is("moved/to", "y") && db->get(db, "new", &value) == ERROR_NOT_FOUND);
    CHECK(UPDATE({ .action = DB_MOVE, .key = "moved", .to = db, .new_key = "other" }) ==
          ERROR_FILE_EXISTS);
    CHECK(UPDATE({ .action = DB_MOVE, .key = "moved", .to = db, .new_key = "other",
                   .replace = true }) == OK && text_is("other/to", "y"));
}

/* Moving, with what is open: the folder itself, and a link in it. */
static inline void folder_test_moves(FileTree *v, const char *path)
{
    char full[60], target[TARGET_SIZE];
    OpenResource *open;
    Resource *inside;

    CHECK(tree_create_folder(v, "db/in") == OK);
    snprintf(full, sizeof full, "%s/in", path);
    CHECK(resolver_open(full, OPEN_READ, &open) == OK && resolver_begin(open, &inside) == OK);
    CHECK(UPDATE({ .action = DB_MOVE, .key = "a~0b", .to = inside, .new_key = "moved" }) == OK);
    CHECK(tree_has(v, "db/in/moved", "12345") && tree_look(v, "db/a~b") == ERROR_FILE_NOT_FOUND);
    CHECK(UPDATE({ .action = DB_REMOVE, .key = "in" }) == ERROR_FILE_NOT_EMPTY);
    CHECK(UPDATE({ .action = DB_MOVE, .key = "in", .to = inside, .new_key = "x" }) ==
          ERROR_BAD_REQUEST); /* inside itself */

    CHECK(tree_rename(v, "db", "db moved") == OK);
    CHECK(text_is("in/type", "folder"));
    CHECK(inside->update(inside, (DbChange[]){
              { .action = DB_MOVE, .key = "moved", .to = db, .new_key = "a~0b" }, { 0 } }) == OK);
    CHECK(tree_has(v, "db moved/a~b", "12345"));
    CHECK(UPDATE({ .action = DB_MOVE, .key = "in", .to = db, .new_key = "in2" }) == OK);
    CHECK(inside->update(inside, (DbChange[]){ set_empty("link"), set_text("link/type", "link"),
                                               set_text("link/to", "/x"), { 0 } }) == OK);
    CHECK(tree_read_link(v, "db moved/in2/link", target, sizeof target) == OK &&
          strcmp(target, "/x") == 0);
    CHECK(tree_remove(v, "db moved/in2/link") == OK && tree_rename(v, "db moved", "db") == OK);
    CHECK(UPDATE({ .action = DB_REMOVE, .key = "in2" }) == OK);
    resolver_end(open);
    resolver_close(open);
}

/* path: of the folder "db" for the resolver, such as "/tmp/db". */
static inline void folder_test_database(FileTree *v, const char *path)
{
    OpenResource *open, *same;
    Resource *other;

    CHECK(tree_create_folder(v, "db") == OK && tree_create_link(v, "db/link", "x") == OK);
    CHECK(resolver_open(path, OPEN_READ, &open) == OK && resolver_begin(open, &db) == OK);
    CHECK(resolver_open(path, OPEN_READ, &same) == OK && resolver_begin(same, &other) == OK);
    CHECK(other == db);
    resolver_end(same);
    resolver_close(same);
    folder_test_values(v);
    folder_test_updates();
    CHECK(UPDATE(set_bool("a~0b/read_only", false)) == OK);
    folder_test_moves(v, path);
    CHECK(UPDATE({ .action = DB_REMOVE, .key = "a~0b" }, { .action = DB_REMOVE, .key = "other" },
                 { .action = DB_REMOVE, .key = "link" }) == OK);

    /* A folder that was removed while open has nothing, and takes nothing. */
    CHECK(tree_remove(v, "db") == OK);
    CHECK(UPDATE(set_empty("x"), set_text("x/type", "folder")) == ERROR_FILE_NOT_FOUND);
    resolver_end(open);
    resolver_close(open);
}

#endif
