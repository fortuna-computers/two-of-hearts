/* The calls for databases and folders. Keys, texts and values are copied before they are used; only what is
 * read goes straight to the program's memory, since it is only data. */
#include "database.h"

#include "calls.h"
#include "handles.h"
#include "program-memory.h"
#include "resolver/db-node.h"

#define KEY_SIZE 4096 /* the longest key of a program, with its zero */

static char *copy_key_in(Process *process, long key, Error *error)
{
    return copy_text_in(process, (const char *)key, KEY_SIZE, error);
}

/* A database of the program and a key, during a call. */
typedef struct {
    Database *db;
    char *key;
} Use;

/* After an error there is no end_use. */
static Error begin_use(Process *process, long handle, long key, Use *use)
{
    void *db;
    Error e;

    use->key = copy_key_in(process, key, &e);
    if (!use->key)
        return e;
    e = handle_begin(process, handle, HANDLE_DATABASE, &db);
    if (e != OK)
        mem_free(use->key);
    else
        use->db = db;
    return e;
}

static void end_use(Process *process, long handle, Use *use)
{
    handle_end(process, handle);
    mem_free(use->key);
}

/* What was opened becomes a handle, or is closed if it can't. *handle stays 0 after an error. */
static Error give_handle(Process *process, Error e, HandleType type, void *open, const char *path,
                         long *handle)
{
    if (e != OK)
        return e;
    e = handle_add(process, type, open, path, handle);
    if (e != OK && type == HANDLE_DATABASE)
        db_abandon(open);
    else if (e != OK && type == HANDLE_KEYS)
        db_keys_end(open);
    else if (e != OK)
        stream_close(open);
    return e;
}

/* ---- Opening and closing ---- */

long call_db_open(Process *process, const long args[6])
{
    int *to_line = (int *)args[3], line = 0;
    long handle = 0;
    Database *db;
    Error e;
    char *path = copy_path_in(process, (const char *)args[0], &e);

    if (path) {
        e = db_open(path, (unsigned)args[1], &db, &line, (uint32_t)args[4]);
        e = give_handle(process, e, HANDLE_DATABASE, db, path, &handle);
        mem_free(path);
    }
    /* If an address is bad, the program ends, and with it the handle. */
    if (copy_out(process, (long *)args[2], &handle, sizeof handle) && to_line)
        copy_out(process, to_line, &line, sizeof line);
    return error_for_program(e);
}

long call_db_close(Process *process, const long args[6])
{
    return error_for_program(handle_close(process, args[0], HANDLE_DATABASE));
}

long call_db_undo(Process *process, const long args[6])
{
    void *db;
    Error e = handle_begin(process, args[0], HANDLE_DATABASE, &db);

    if (e == OK) {
        db_undo(db);
        handle_end(process, args[0]);
    }
    return error_for_program(e);
}

/* ---- Reading ---- */

long call_db_get_type(Process *process, const long args[6])
{
    DbType type;
    Use use;
    Error e = begin_use(process, args[0], args[1], &use);

    if (e == OK) {
        e = db_get_type(use.db, use.key, &type);
        end_use(process, args[0], &use);
    }
    if (e == OK)
        copy_out(process, (DbType *)args[2], &type, sizeof type);
    return error_for_program(e);
}

static Error get_simple(Process *process, const Use *use, DbType type, void *to)
{
    bool boolean;
    int64_t integer;
    double decimal;
    Error e;

    switch (type) {
    case DB_BOOL:
        e = db_get_bool(use->db, use->key, &boolean);
        if (e == OK)
            copy_out(process, to, &boolean, sizeof boolean);
        return e;
    case DB_INT:
        e = db_get_int(use->db, use->key, &integer);
        if (e == OK)
            copy_out(process, to, &integer, sizeof integer);
        return e;
    case DB_DECIMAL:
        e = db_get_decimal(use->db, use->key, &decimal);
        if (e == OK)
            copy_out(process, to, &decimal, sizeof decimal);
        return e;
    default:
        return ERROR_BAD_REQUEST;
    }
}

typedef Error GetText(Database *db, const char *key, char *text, size_t size, size_t *needed);

/* args: the database, the key, and then as here. */
static long get_text(Process *process, const long args[6], GetText *get, char *text, size_t size,
                     size_t *to_needed)
{
    size_t needed = 0; /* never less than 1 if there is a text */
    Use use;

    if (!process_memory_ok(process, text, size, true))
        return 0;
    Error e = begin_use(process, args[0], args[1], &use);
    if (e == OK) {
        e = get(use.db, use.key, text, size, &needed);
        end_use(process, args[0], &use);
    }
    if (needed > 0 && to_needed)
        copy_out(process, to_needed, &needed, sizeof needed);
    return error_for_program(e);
}

long call_db_get(Process *process, const long args[6])
{
    DbType type = (DbType)args[2];
    void *to = (void *)args[3];
    Use use;

    if (type == DB_TEXT)
        return get_text(process, args, db_get_text, to, (size_t)args[4], (size_t *)args[5]);
    Error e = begin_use(process, args[0], args[1], &use);
    if (e == OK) {
        e = get_simple(process, &use, type, to);
        end_use(process, args[0], &use);
    }
    return error_for_program(e);
}

long call_db_get_comment(Process *process, const long args[6])
{
    return get_text(process, args, db_get_comment, (char *)args[2], (size_t)args[3],
                    (size_t *)args[4]);
}

/* ---- Changing ---- */

/* The value that the program points to; its text is to be freed. */
static Error copy_value_in(Process *process, DbType type, const void *from, DbValue *value)
{
    unsigned char boolean; /* the program may have put any number there */
    Error e = OK;
    bool ok = true;

    *value = (DbValue){ .type = type };
    switch (type) {
    case DB_NULL:
    case DB_LIST:
    case DB_OBJECT:
        return OK;
    case DB_BOOL:
        ok = copy_in(process, &boolean, from, sizeof boolean);
        value->boolean = ok && boolean != 0;
        break;
    case DB_INT:
        ok = copy_in(process, &value->integer, from, sizeof value->integer);
        break;
    case DB_DECIMAL:
        ok = copy_in(process, &value->decimal, from, sizeof value->decimal);
        break;
    case DB_TEXT:
        value->text = copy_text_in(process, from, DB_TEXT_MAX, &e);
        return value->text ? OK : e;
    default:
        return ERROR_BAD_REQUEST;
    }
    return ok ? OK : ERROR_STOPPED;
}

static Error set_value(const Use *use, const DbValue *value)
{
    switch (value->type) {
    case DB_NULL:
        return db_set_null(use->db, use->key);
    case DB_BOOL:
        return db_set_bool(use->db, use->key, value->boolean);
    case DB_INT:
        return db_set_int(use->db, use->key, value->integer);
    case DB_DECIMAL:
        return db_set_decimal(use->db, use->key, value->decimal);
    case DB_TEXT:
        return db_set_text(use->db, use->key, value->text);
    default:
        return db_set_empty(use->db, use->key, value->type);
    }
}

long call_db_set(Process *process, const long args[6])
{
    DbValue value;
    Use use;
    Error e = copy_value_in(process, (DbType)args[2], (const void *)args[3], &value);

    if (e == OK)
        e = begin_use(process, args[0], args[1], &use);
    if (e == OK) {
        e = set_value(&use, &value);
        end_use(process, args[0], &use);
    }
    mem_free(value.text);
    return error_for_program(e);
}

long call_db_remove(Process *process, const long args[6])
{
    Use use;
    Error e = begin_use(process, args[0], args[1], &use);

    if (e == OK) {
        e = db_remove(use.db, use.key);
        end_use(process, args[0], &use);
    }
    return error_for_program(e);
}

long call_db_set_comment(Process *process, const long args[6])
{
    const char *from = (const char *)args[2];
    char *text = NULL;
    Use use;
    Error e = OK;

    if (from && !(text = copy_text_in(process, from, DB_TEXT_MAX, &e)))
        return error_for_program(e);
    e = begin_use(process, args[0], args[1], &use);
    if (e == OK) {
        e = db_set_comment(use.db, use.key, text);
        end_use(process, args[0], &use);
    }
    mem_free(text);
    return error_for_program(e);
}

long call_db_move(Process *process, const long args[6])
{
    void *to;
    Use from;
    Error e;
    char *new_key = copy_key_in(process, args[3], &e);

    if (!new_key)
        return error_for_program(e);
    e = begin_use(process, args[0], args[1], &from);
    if (e == OK) {
        e = handle_begin(process, args[2], HANDLE_DATABASE, &to); /* it may be the same handle */
        if (e == OK) {
            e = db_move(from.db, from.key, to, new_key, args[4] != 0);
            handle_end(process, args[2]);
        }
        end_use(process, args[0], &from);
    }
    mem_free(new_key);
    return error_for_program(e);
}

long call_db_subscribe(Process *process, const long args[6])
{
    long handle = 0;
    Stream *changes;
    Use use;
    Error e = begin_use(process, args[0], args[1], &use);

    if (e == OK) {
        e = db_subscribe(use.db, use.key, &changes);
        end_use(process, args[0], &use);
        e = give_handle(process, e, HANDLE_STREAM, changes, "", &handle);
    }
    copy_out(process, (long *)args[2], &handle, sizeof handle);
    return error_for_program(e);
}

/* ---- Going through the values ---- */

long call_db_keys_start(Process *process, const long args[6])
{
    long handle = 0;
    Keys *keys;
    Use use;
    Error e = begin_use(process, args[0], args[1], &use);

    if (e == OK) {
        e = db_keys_start(use.db, use.key, &keys);
        end_use(process, args[0], &use);
        e = give_handle(process, e, HANDLE_KEYS, keys, "", &handle);
    }
    copy_out(process, (long *)args[2], &handle, sizeof handle);
    return error_for_program(e);
}

long call_db_keys_next(Process *process, const long args[6])
{
    char *name = (char *)args[1];
    size_t size = (size_t)args[2];
    DbValue value;
    void *keys;

    if (!copy_in(process, &value, (const DbValue *)args[3], sizeof value) ||
        !process_memory_ok(process, value.text, value.text_size, true) ||
        (name && !process_memory_ok(process, name, size, true)))
        return 0;
    Error e = handle_begin(process, args[0], HANDLE_KEYS, &keys);
    if (e == OK) {
        e = db_keys_next(keys, name, size, &value);
        handle_end(process, args[0]);
    }
    copy_out(process, (DbValue *)args[3], &value, sizeof value);
    return error_for_program(e);
}

long call_db_keys_enter(Process *process, const long args[6])
{
    long handle = 0;
    void *keys;
    Keys *inside;
    Error e = handle_begin(process, args[0], HANDLE_KEYS, &keys);

    if (e == OK) {
        e = db_keys_enter(keys, &inside);
        handle_end(process, args[0]);
        e = give_handle(process, e, HANDLE_KEYS, inside, "", &handle);
    }
    copy_out(process, (long *)args[1], &handle, sizeof handle);
    return error_for_program(e);
}

long call_db_keys_end(Process *process, const long args[6])
{
    return error_for_program(handle_close(process, args[0], HANDLE_KEYS));
}
