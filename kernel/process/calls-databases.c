/* The calls for databases and folders. Keys, texts and values are copied before they are used; only what is
 * read goes straight to the program's memory, since it is only data. */
#include "database.h"

#include "calls.h"
#include "given.h"
#include "handles.h"
#include "program-memory.h"
#include "resolver/db-node.h"

#define KEY_SIZE 4096 /* the longest key of a program, with its zero */

static char *copy_key_in(ProcessThread *thread, long key, Error *error)
{
    return copy_text_in(thread, (const char *)key, KEY_SIZE, error);
}

/* What was opened becomes a handle, or is closed if it can't. *handle is 0 after an error. */
static Error give_handle(Process *process, Error e, HandleType type, void *open, const char *path,
                         long *handle)
{
    *handle = 0;
    if (e != OK)
        return error_for_program(e);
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

Error process_db_open(Process *process, const char *path, unsigned how, uint32_t limit_ms,
                      long *handle, int *bad_line)
{
    Database *db;

    *bad_line = 0;
    Error e = db_open(path, how, &db, bad_line, limit_ms);
    return give_handle(process, e, HANDLE_DATABASE, db, path, handle);
}

long call_db_open(ProcessThread *thread, const long args[6])
{
    int *to_line = (int *)args[3], line = 0;
    long handle = 0;
    Error e;
    char *path = copy_path_in(thread, (const char *)args[0], &e);

    if (path)
        e = process_db_open(thread->process, path, (unsigned)args[1], (uint32_t)args[4], &handle, &line);
    if (path && e == ERROR_WRONG_TYPE)
        e = given_open(thread->process, path, (unsigned)args[1], HANDLE_DATABASE, &handle);
    mem_free(path);
    /* If an address is bad, the program ends, and with it the handle. */
    if (copy_out(thread, (long *)args[2], &handle, sizeof handle) && to_line)
        copy_out(thread, to_line, &line, sizeof line);
    return error_for_program(e);
}

long call_db_close(ProcessThread *thread, const long args[6])
{
    return process_close(thread->process, args[0], HANDLE_DATABASE);
}

Error process_db_undo(Process *process, long handle)
{
    void *db;
    Error e = handle_begin(process, handle, HANDLE_DATABASE, &db);

    if (e == OK) {
        db_undo(db);
        handle_end(process, handle);
    }
    return e;
}

long call_db_undo(ProcessThread *thread, const long args[6])
{
    return process_db_undo(thread->process, args[0]);
}

/* ---- Reading ---- */

Error process_db_get_type(Process *process, long handle, const char *key, DbType *type)
{
    void *db;
    Error e = handle_begin(process, handle, HANDLE_DATABASE, &db);

    if (e == OK) {
        e = db_get_type(db, key, type);
        handle_end(process, handle);
    }
    return error_for_program(e);
}

long call_db_get_type(ProcessThread *thread, const long args[6])
{
    DbType type;
    Error e;
    char *key = copy_key_in(thread, args[1], &e);

    if (key)
        e = process_db_get_type(thread->process, args[0], key, &type);
    mem_free(key);
    if (e == OK)
        copy_out(thread, (DbType *)args[2], &type, sizeof type);
    return error_for_program(e);
}

static Error get_value(Database *db, const char *key, DbValue *value, size_t *needed)
{
    switch (value->type) {
    case DB_BOOL:
        return db_get_bool(db, key, &value->boolean);
    case DB_INT:
        return db_get_int(db, key, &value->integer);
    case DB_DECIMAL:
        return db_get_decimal(db, key, &value->decimal);
    case DB_TEXT:
        return db_get_text(db, key, value->text, value->text_size, needed);
    default:
        return ERROR_BAD_REQUEST;
    }
}

Error process_db_get(Process *process, long handle, const char *key, DbValue *value, size_t *needed)
{
    void *db;
    Error e = handle_begin(process, handle, HANDLE_DATABASE, &db);

    *needed = 0; /* never less than 1 if there is a text */
    if (e == OK) {
        e = get_value(db, key, value, needed);
        handle_end(process, handle);
    }
    return error_for_program(e);
}

static void copy_value_out(ProcessThread *thread, const DbValue *value, void *to)
{
    if (value->type == DB_BOOL)
        copy_out(thread, to, &value->boolean, sizeof value->boolean);
    else if (value->type == DB_INT)
        copy_out(thread, to, &value->integer, sizeof value->integer);
    else if (value->type == DB_DECIMAL)
        copy_out(thread, to, &value->decimal, sizeof value->decimal);
}

long call_db_get(ProcessThread *thread, const long args[6])
{
    DbValue value = { .type = (DbType)args[2] };
    void *to = (void *)args[3];
    size_t needed = 0, *to_needed = value.type == DB_TEXT ? (size_t *)args[5] : NULL;
    Error e;

    if (value.type == DB_TEXT) {
        value.text = to;
        value.text_size = (size_t)args[4];
        if (!process_memory_ok(thread, to, value.text_size, true))
            return 0;
    }
    char *key = copy_key_in(thread, args[1], &e);
    if (key)
        e = process_db_get(thread->process, args[0], key, &value, &needed);
    mem_free(key);
    if (e == OK)
        copy_value_out(thread, &value, to);
    if (needed > 0 && to_needed)
        copy_out(thread, to_needed, &needed, sizeof needed);
    return error_for_program(e);
}

Error process_db_get_comment(Process *process, long handle, const char *key, char *text, size_t size,
                             size_t *needed)
{
    void *db;
    Error e = handle_begin(process, handle, HANDLE_DATABASE, &db);

    *needed = 0;
    if (e == OK) {
        e = db_get_comment(db, key, text, size, needed);
        handle_end(process, handle);
    }
    return error_for_program(e);
}

long call_db_get_comment(ProcessThread *thread, const long args[6])
{
    char *text = (char *)args[2];
    size_t size = (size_t)args[3], needed = 0;
    Error e;

    if (!process_memory_ok(thread, text, size, true))
        return 0;
    char *key = copy_key_in(thread, args[1], &e);
    if (key)
        e = process_db_get_comment(thread->process, args[0], key, text, size, &needed);
    mem_free(key);
    if (needed > 0 && args[4])
        copy_out(thread, (size_t *)args[4], &needed, sizeof needed);
    return error_for_program(e);
}

/* ---- Changing ---- */

/* The value that the program points to; its text is to be freed. */
static Error copy_value_in(ProcessThread *thread, DbType type, const void *from, DbValue *value)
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
        ok = copy_in(thread, &boolean, from, sizeof boolean);
        value->boolean = ok && boolean != 0;
        break;
    case DB_INT:
        ok = copy_in(thread, &value->integer, from, sizeof value->integer);
        break;
    case DB_DECIMAL:
        ok = copy_in(thread, &value->decimal, from, sizeof value->decimal);
        break;
    case DB_TEXT:
        value->text = copy_text_in(thread, from, DB_TEXT_MAX, &e);
        return value->text ? OK : e;
    default:
        return ERROR_BAD_REQUEST;
    }
    return ok ? OK : ERROR_STOPPED;
}

static Error set_value(Database *db, const char *key, const DbValue *value)
{
    switch (value->type) {
    case DB_NULL:
        return db_set_null(db, key);
    case DB_BOOL:
        return db_set_bool(db, key, value->boolean);
    case DB_INT:
        return db_set_int(db, key, value->integer);
    case DB_DECIMAL:
        return db_set_decimal(db, key, value->decimal);
    case DB_TEXT:
        return db_set_text(db, key, value->text);
    default:
        return db_set_empty(db, key, value->type);
    }
}

Error process_db_set(Process *process, long handle, const char *key, const DbValue *value)
{
    void *db;
    Error e = handle_begin(process, handle, HANDLE_DATABASE, &db);

    if (e == OK) {
        e = set_value(db, key, value);
        handle_end(process, handle);
    }
    return error_for_program(e);
}

long call_db_set(ProcessThread *thread, const long args[6])
{
    DbValue value;
    char *key = NULL;
    Error e = copy_value_in(thread, (DbType)args[2], (const void *)args[3], &value);

    if (e == OK)
        key = copy_key_in(thread, args[1], &e);
    if (key)
        e = process_db_set(thread->process, args[0], key, &value);
    mem_free(key);
    mem_free(value.text);
    return error_for_program(e);
}

Error process_db_remove(Process *process, long handle, const char *key)
{
    void *db;
    Error e = handle_begin(process, handle, HANDLE_DATABASE, &db);

    if (e == OK) {
        e = db_remove(db, key);
        handle_end(process, handle);
    }
    return error_for_program(e);
}

long call_db_remove(ProcessThread *thread, const long args[6])
{
    Error e;
    char *key = copy_key_in(thread, args[1], &e);

    if (key)
        e = process_db_remove(thread->process, args[0], key);
    mem_free(key);
    return error_for_program(e);
}

Error process_db_set_comment(Process *process, long handle, const char *key, const char *text)
{
    void *db;
    Error e = handle_begin(process, handle, HANDLE_DATABASE, &db);

    if (e == OK) {
        e = db_set_comment(db, key, text);
        handle_end(process, handle);
    }
    return error_for_program(e);
}

long call_db_set_comment(ProcessThread *thread, const long args[6])
{
    const char *from = (const char *)args[2];
    char *text = NULL;
    Error e;

    if (from && !(text = copy_text_in(thread, from, DB_TEXT_MAX, &e)))
        return error_for_program(e);
    char *key = copy_key_in(thread, args[1], &e);
    if (key)
        e = process_db_set_comment(thread->process, args[0], key, text);
    mem_free(key);
    mem_free(text);
    return error_for_program(e);
}

Error process_db_move(Process *process, long from, const char *key, long to, const char *new_key,
                      bool replace)
{
    void *from_db, *to_db;
    Error e = handle_begin(process, from, HANDLE_DATABASE, &from_db);

    if (e != OK)
        return e;
    e = handle_begin(process, to, HANDLE_DATABASE, &to_db); /* it may be the same handle */
    if (e == OK) {
        e = db_move(from_db, key, to_db, new_key, replace);
        handle_end(process, to);
    }
    handle_end(process, from);
    return error_for_program(e);
}

long call_db_move(ProcessThread *thread, const long args[6])
{
    Error e;
    char *key = NULL, *new_key = copy_key_in(thread, args[3], &e);

    if (new_key)
        key = copy_key_in(thread, args[1], &e);
    if (key)
        e = process_db_move(thread->process, args[0], key, args[2], new_key, args[4] != 0);
    mem_free(key);
    mem_free(new_key);
    return error_for_program(e);
}

Error process_db_subscribe(Process *process, long handle, const char *key, long *changes)
{
    Stream *stream = NULL;
    void *db;
    Error e = handle_begin(process, handle, HANDLE_DATABASE, &db);

    if (e == OK) {
        e = db_subscribe(db, key, &stream);
        handle_end(process, handle);
    }
    return give_handle(process, e, HANDLE_STREAM, stream, "", changes);
}

/* For the two calls that give a handle for a key. */
static long open_at_key(ProcessThread *thread, const long args[6],
                        Error (*open)(Process *process, long handle, const char *key, long *opened))
{
    long opened = 0;
    Error e;
    char *key = copy_key_in(thread, args[1], &e);

    if (key)
        e = open(thread->process, args[0], key, &opened);
    mem_free(key);
    copy_out(thread, (long *)args[2], &opened, sizeof opened);
    return error_for_program(e);
}

long call_db_subscribe(ProcessThread *thread, const long args[6])
{
    return open_at_key(thread, args, process_db_subscribe);
}

/* ---- Going through the values ---- */

Error process_db_keys_start(Process *process, long handle, const char *inside, long *keys)
{
    Keys *started = NULL;
    void *db;
    Error e = handle_begin(process, handle, HANDLE_DATABASE, &db);

    if (e == OK) {
        e = db_keys_start(db, inside, &started);
        handle_end(process, handle);
    }
    return give_handle(process, e, HANDLE_KEYS, started, "", keys);
}

long call_db_keys_start(ProcessThread *thread, const long args[6])
{
    return open_at_key(thread, args, process_db_keys_start);
}

Error process_db_keys_next(Process *process, long keys, char *name, size_t size, DbValue *value)
{
    void *open;
    Error e = handle_begin(process, keys, HANDLE_KEYS, &open);

    if (e == OK) {
        e = db_keys_next(open, name, size, value);
        handle_end(process, keys);
    }
    return error_for_program(e);
}

long call_db_keys_next(ProcessThread *thread, const long args[6])
{
    char *name = (char *)args[1];
    size_t size = (size_t)args[2];
    DbValue value;

    if (!copy_in(thread, &value, (const DbValue *)args[3], sizeof value) ||
        !process_memory_ok(thread, value.text, value.text_size, true) ||
        (name && !process_memory_ok(thread, name, size, true)))
        return 0;
    Error e = process_db_keys_next(thread->process, args[0], name, size, &value);
    copy_out(thread, (DbValue *)args[3], &value, sizeof value);
    return e;
}

Error process_db_keys_enter(Process *process, long keys, long *inside)
{
    Keys *entered = NULL;
    void *open;
    Error e = handle_begin(process, keys, HANDLE_KEYS, &open);

    if (e == OK) {
        e = db_keys_enter(open, &entered);
        handle_end(process, keys);
    }
    return give_handle(process, e, HANDLE_KEYS, entered, "", inside);
}

long call_db_keys_enter(ProcessThread *thread, const long args[6])
{
    long inside;
    Error e = process_db_keys_enter(thread->process, args[0], &inside);

    copy_out(thread, (long *)args[1], &inside, sizeof inside);
    return e;
}

long call_db_keys_end(ProcessThread *thread, const long args[6])
{
    return process_close(thread->process, args[0], HANDLE_KEYS);
}
