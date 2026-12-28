/* A database of any values, with comments, for the tests of the database calls; and short forms of the
 * calls. */
#ifndef DATABASE_VALUES_H
#define DATABASE_VALUES_H

#include "database.h"
#include "resolver/db-memory.h"
#include "resolver/folder.h"
#include "resolver/json.h"
#include "test.h"

typedef struct {
    Resource resource; /* first */
    MemoryDatabase *db;
    Error refuse; /* if not OK, the answer of its update */
    atomic_bool running;
} Values;

static atomic_int gets;    /* calls of get_value */
static atomic_int updates; /* and of all updates */

static inline Error list_values(Resource *resource, const char *inside, Names *names)
{
    return db_memory_list(((Values *)resource)->db, inside, names);
}

static inline Error get_value(Resource *resource, const char *key, DbValue *value)
{
    atomic_fetch_add(&gets, 1);
    return db_memory_get(((Values *)resource)->db, key, value);
}

static inline Error get_values_comment(Resource *resource, const char *key, char *text,
                                       size_t size, size_t *needed)
{
    return db_memory_get_comment(((Values *)resource)->db, key, text, size, needed);
}

static inline Error update_values(Resource *resource, const DbChange *changes)
{
    Values *v = (Values *)resource;

    CHECK(!atomic_exchange(&v->running, true)); /* one at a time */
    atomic_fetch_add(&updates, 1);
    Error e = v->refuse != OK ? v->refuse : db_memory_update(v->db, changes);
    atomic_store(&v->running, false);
    return e;
}

#define VALUES { .resource = { .type = RESOURCE_DATABASE, .list = list_values, .get = get_value, \
                               .get_comment = get_values_comment, .update = update_values } }

/* Never while others use them. */
static inline void fill(Values *v, const char *json)
{
    Node *root;
    int line;

    CHECK(json_read(json, strlen(json), 1024 * 1024, &root, &line) == OK);
    if (v->db)
        db_memory_free(v->db);
    v->db = db_memory_create(root);
}

/* What the module has, whatever is changed and not flushed. */
static inline bool has(const Values *v, const char *json)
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

/* ---- Help ---- */

static inline Database *open_db(const char *path, unsigned how)
{
    Database *db = NULL;
    int line = 5;

    CHECK(db_open(path, how, &db, &line, 0) == OK && db && line == 0);
    if (!db)
        test_end();
    return db;
}

static inline int64_t int_of(Database *db, const char *key)
{
    int64_t value = -1;

    CHECK(db_get_int(db, key, &value) == OK || value == -1);
    return value;
}

static inline bool text_is(Database *db, const char *key, const char *expected)
{
    char text[64];
    size_t needed = 0;

    return db_get_text(db, key, text, sizeof text, &needed) == OK &&
           strcmp(text, expected) == 0 && needed == strlen(expected) + 1;
}

static inline bool comment_is(Database *db, const char *key, const char *expected)
{
    char text[64];
    size_t needed = 0;

    return db_get_comment(db, key, text, sizeof text, &needed) == OK &&
           strcmp(text, expected) == 0 && needed == strlen(expected) + 1;
}

static inline Error type_error(Database *db, const char *key)
{
    DbType type;

    return db_get_type(db, key, &type);
}

static inline bool type_is(Database *db, const char *key, DbType expected)
{
    DbType type;

    return db_get_type(db, key, &type) == OK && type == expected;
}

#endif
