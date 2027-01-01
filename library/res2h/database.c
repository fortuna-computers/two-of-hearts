/* res2h: databases. Each function is one call of the kernel: doc/internals/calls.md. */
#include "res2h.h"

#include "calls.h"

Error res2h_db_open(const char *path, unsigned how, Database **db, int *bad_line, uint32_t limit_ms)
{
    return (Error)kernel_call(CALL_DB_OPEN, (long)path, (long)how, (long)db, (long)bad_line,
                              (long)limit_ms, 0);
}

Error res2h_db_close(Database *db)
{
    return (Error)kernel_call(CALL_DB_CLOSE, (long)db, 0, 0, 0, 0, 0);
}

void res2h_db_undo(Database *db)
{
    kernel_call(CALL_DB_UNDO, (long)db, 0, 0, 0, 0, 0);
}

Error res2h_db_get_type(Database *db, const char *key, DbType *type)
{
    return (Error)kernel_call(CALL_DB_GET_TYPE, (long)db, (long)key, (long)type, 0, 0, 0);
}

static Error get(Database *db, const char *key, DbType type, void *to, size_t size, size_t *needed)
{
    return (Error)kernel_call(CALL_DB_GET, (long)db, (long)key, (long)type, (long)to, (long)size,
                              (long)needed);
}

Error res2h_db_get_bool(Database *db, const char *key, bool *value)
{
    return get(db, key, DB_BOOL, value, 0, NULL);
}

Error res2h_db_get_int(Database *db, const char *key, int64_t *value)
{
    return get(db, key, DB_INT, value, 0, NULL);
}

Error res2h_db_get_decimal(Database *db, const char *key, double *value)
{
    return get(db, key, DB_DECIMAL, value, 0, NULL);
}

Error res2h_db_get_text(Database *db, const char *key, char *text, size_t size, size_t *needed)
{
    return get(db, key, DB_TEXT, text, size, needed);
}

Error res2h_db_get_comment(Database *db, const char *key, char *text, size_t size, size_t *needed)
{
    return (Error)kernel_call(CALL_DB_GET_COMMENT, (long)db, (long)key, (long)text, (long)size,
                              (long)needed, 0);
}

static Error set(Database *db, const char *key, DbType type, const void *from)
{
    return (Error)kernel_call(CALL_DB_SET, (long)db, (long)key, (long)type, (long)from, 0, 0);
}

Error res2h_db_set_null(Database *db, const char *key)
{
    return set(db, key, DB_NULL, NULL);
}

Error res2h_db_set_bool(Database *db, const char *key, bool value)
{
    return set(db, key, DB_BOOL, &value);
}

Error res2h_db_set_int(Database *db, const char *key, int64_t value)
{
    return set(db, key, DB_INT, &value);
}

Error res2h_db_set_decimal(Database *db, const char *key, double value)
{
    return set(db, key, DB_DECIMAL, &value);
}

Error res2h_db_set_text(Database *db, const char *key, const char *value)
{
    return set(db, key, DB_TEXT, value);
}

Error res2h_db_set_empty(Database *db, const char *key, DbType type)
{
    return type == DB_LIST || type == DB_OBJECT ? set(db, key, type, NULL) : ERROR_BAD_REQUEST;
}

Error res2h_db_set_comment(Database *db, const char *key, const char *text)
{
    return (Error)kernel_call(CALL_DB_SET_COMMENT, (long)db, (long)key, (long)text, 0, 0, 0);
}

Error res2h_db_remove(Database *db, const char *key)
{
    return (Error)kernel_call(CALL_DB_REMOVE, (long)db, (long)key, 0, 0, 0, 0);
}

Error res2h_db_move(Database *from, const char *key, Database *to, const char *new_key, bool replace)
{
    return (Error)kernel_call(CALL_DB_MOVE, (long)from, (long)key, (long)to, (long)new_key, replace, 0);
}

Error res2h_db_subscribe(Database *db, const char *key, Stream **changes)
{
    return (Error)kernel_call(CALL_DB_SUBSCRIBE, (long)db, (long)key, (long)changes, 0, 0, 0);
}

Error res2h_db_keys_start(Database *db, const char *inside, Keys **keys)
{
    return (Error)kernel_call(CALL_DB_KEYS_START, (long)db, (long)inside, (long)keys, 0, 0, 0);
}

Error res2h_db_keys_next(Keys *keys, char *name, size_t size, DbValue *value)
{
    return (Error)kernel_call(CALL_DB_KEYS_NEXT, (long)keys, (long)name, (long)size, (long)value, 0, 0);
}

Error res2h_db_keys_enter(Keys *keys, Keys **inside)
{
    return (Error)kernel_call(CALL_DB_KEYS_ENTER, (long)keys, (long)inside, 0, 0, 0, 0);
}

void res2h_db_keys_end(Keys *keys)
{
    kernel_call(CALL_DB_KEYS_END, (long)keys, 0, 0, 0, 0, 0);
}
