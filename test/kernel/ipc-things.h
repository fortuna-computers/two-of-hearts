/* For the tests of /shared: creating things, and short forms of the calls. */
#ifndef IPC_THINGS_H
#define IPC_THINGS_H

#include <stdlib.h>

#include "block.h"
#include "database.h"
#include "ipc.h"
#include "part.h"
#include "ramdisk.h"
#include "resolver.h"
#include "test.h"

static inline uint64_t read_value(const char *name)
{
    ValueData data = { 0 };
    PartValue value;

    CHECK(part_value_find(part_find("ipc"), name, &value));
    CHECK(part_value_read(&value, &data) == OK);
    return data.unsigned_number;
}

/* Sets the next of these values of something new, such as "type=stream queue=100 pipe=true", and returns
 * the rest. A text with a ' before it isn't taken as a number. Short, since the board's tests have little
 * room. */
static inline const char *set_option(Database *db, const char *name, const char *options, Error *e)
{
    int size = (int)strcspn(options, "="), length = (int)strcspn(options, " ");
    const char *start = options + size + 1;
    char key[40], value[40];

    snprintf(key, sizeof key, "%s/%.*s", name, size, options);
    snprintf(value, sizeof value, "%.*s", length - size - 1, start);
    if (*value == '-' || (*value >= '0' && *value <= '9'))
        *e = db_set_int(db, key, strtoll(value, NULL, 10));
    else if (strcmp(value, "true") == 0 || strcmp(value, "false") == 0)
        *e = db_set_bool(db, key, *value == 't');
    else
        *e = db_set_text(db, key, value + (*value == '\''));
    return options + length + (options[length] == ' ');
}

/* Without a flush. */
static inline Error set_new(Database *db, const char *name, const char *options)
{
    Error e = db_set_empty(db, name, DB_OBJECT);

    while (e == OK && *options)
        options = set_option(db, name, options, &e);
    return e;
}

static inline Error create(Database *db, const char *name, const char *options)
{
    Error e = set_new(db, name, options);

    CHECK(e == OK);
    e = db_flush(db);
    if (e != OK)
        db_undo(db);
    return e;
}

static inline Error remove_name(Database *db, const char *name)
{
    Error e = db_remove(db, name);

    if (e == OK)
        e = db_flush(db);
    if (e != OK)
        db_undo(db);
    return e;
}

static inline Error move_name(Database *from, const char *name, Database *to, const char *new_name,
                       bool replace)
{
    Error e = db_move(from, name, to, new_name, replace);

    if (e == OK)
        e = db_flush(from);
    if (e != OK)
        db_undo(from);
    return e;
}

static inline Database *open_db(const char *path)
{
    Database *db = NULL;
    Error e = db_open(path, OPEN_WRITE, &db, NULL, 0);

    CHECK(e == OK);
    if (e != OK)
        test_end();
    return db;
}

static inline Stream *open_stream(const char *path, unsigned how)
{
    Stream *stream = NULL;
    Error e = stream_open(path, how, &stream, 0);

    CHECK(e == OK);
    if (e != OK)
        test_end();
    return stream;
}

static inline Block *open_block(const char *path)
{
    Block *block = NULL;
    Error e = block_open(path, OPEN_WRITE, &block);

    CHECK(e == OK);
    if (e != OK)
        test_end();
    return block;
}

/* What there is at a path, or not. */
static inline Error look(const char *path)
{
    OpenResource *open;
    Error e = resolver_open(path, OPEN_READ, &open);

    if (e == OK)
        resolver_close(open);
    return e;
}

static inline bool text_is(Database *db, const char *key, const char *expected)
{
    char text[64];

    return db_get_text(db, key, text, sizeof text, NULL) == OK && strcmp(text, expected) == 0;
}

static inline bool int_is(Database *db, const char *key, int64_t expected)
{
    int64_t value;

    return db_get_int(db, key, &value) == OK && value == expected;
}

static inline bool bool_is(Database *db, const char *key, bool expected)
{
    bool value;

    return db_get_bool(db, key, &value) == OK && value == expected;
}

static inline Error type_error(Database *db, const char *key)
{
    DbType type;

    return db_get_type(db, key, &type);
}

static inline Error write_text(Stream *stream, const char *text)
{
    return stream_write(stream, text, strlen(text), NULL, 0);
}

static inline bool reads(Stream *stream, const char *text)
{
    char got[64];
    size_t size;

    return stream_read(stream, got, sizeof got, &size, 0) == OK && size == strlen(text) &&
           memcmp(got, text, size) == 0;
}

static inline Error read_error(Stream *stream)
{
    char byte;

    return stream_read(stream, &byte, 1, NULL, 0);
}

/* The names, with a space after each. */
static inline bool lists(Keys *keys, const char *expected)
{
    char all[200] = "", name[40], text[64];
    size_t length = 0;
    Error e;

    for (;;) {
        DbValue value = { .text = text, .text_size = sizeof text };

        e = db_keys_next(keys, name, sizeof name, &value);
        if (e != OK)
            break;
        length += (size_t)snprintf(all + length, sizeof all - length, "%s ", name);
        CHECK(length < sizeof all);
    }
    db_keys_end(keys);
    if (e == ERROR_KEYS_END && strcmp(all, expected) == 0)
        return true;
    test_print(all);
    return false;
}

static inline Keys *keys_of(Database *db, const char *inside)
{
    Keys *keys = NULL;

    CHECK(db_keys_start(db, inside, &keys) == OK);
    if (!keys)
        test_end();
    return keys;
}

#endif
