/* Linked into every program. */
#include "resources.h"

Error stream_open(const char *path, unsigned how, Stream **stream, uint32_t limit_ms)
{
    return (Error)kernel_call(CALL_STREAM_OPEN, (long)path, (long)how, (long)stream, (long)limit_ms,
                              0, 0);
}

Error stream_close(Stream *stream)
{
    return (Error)kernel_call(CALL_STREAM_CLOSE, (long)stream, 0, 0, 0, 0, 0);
}

Error stream_read(Stream *stream, void *to, size_t size, size_t *got, uint32_t limit_ms)
{
    return (Error)kernel_call(CALL_STREAM_READ, (long)stream, (long)to, (long)size, (long)got,
                              (long)limit_ms, 0);
}

Error stream_read_from(Stream *stream, void *to, size_t size, size_t *got, char *sender,
                       size_t sender_size, uint32_t limit_ms)
{
    const StreamReadFrom r = { .size = size, .to = to, .got = got, .sender = sender,
                               .sender_size = sender_size, .limit_ms = limit_ms };

    return (Error)kernel_call(CALL_STREAM_READ_FROM, (long)stream, (long)&r, 0, 0, 0, 0);
}

Error stream_write(Stream *stream, const void *from, size_t size, size_t *written, uint32_t limit_ms)
{
    return (Error)kernel_call(CALL_STREAM_WRITE, (long)stream, (long)from, (long)size, (long)written,
                              (long)limit_ms, 0);
}

Error stream_move(Stream *stream, int64_t distance, MoveFrom from, uint64_t *position)
{
    return (Error)kernel_call(CALL_STREAM_MOVE, (long)stream, (long)(uint32_t)distance,
                              (long)(uint32_t)((uint64_t)distance >> 32), (long)from, (long)position, 0);
}

Error get_inherited_stream(const char *label, Stream **stream)
{
    return (Error)kernel_call(CALL_GET_INHERITED, HANDLE_STREAM, (long)label, (long)stream, 0, 0, 0);
}

Error get_inherited_block(const char *label, Block **block)
{
    return (Error)kernel_call(CALL_GET_INHERITED, HANDLE_BLOCK, (long)label, (long)block, 0, 0, 0);
}

Error get_inherited_database(const char *label, Database **db)
{
    return (Error)kernel_call(CALL_GET_INHERITED, HANDLE_DATABASE, (long)label, (long)db, 0, 0, 0);
}

void log_text(const char *text, size_t size)
{
    static Stream *log;

    if ((!log && stream_open("/dev/log", OPEN_WRITE, &log, 0) != OK) ||
        stream_write(log, text, size, NULL, FOREVER) != OK)
        program_exit(99);
}

/* ---- Databases ---- */

Error db_open(const char *path, unsigned how, Database **db, int *bad_line, uint32_t limit_ms)
{
    return (Error)kernel_call(CALL_DB_OPEN, (long)path, (long)how, (long)db, (long)bad_line,
                              (long)limit_ms, 0);
}

Error db_close(Database *db)
{
    return (Error)kernel_call(CALL_DB_CLOSE, (long)db, 0, 0, 0, 0, 0);
}

void db_undo(Database *db)
{
    kernel_call(CALL_DB_UNDO, (long)db, 0, 0, 0, 0, 0);
}

Error db_get_type(Database *db, const char *key, DbType *type)
{
    return (Error)kernel_call(CALL_DB_GET_TYPE, (long)db, (long)key, (long)type, 0, 0, 0);
}

static Error get(Database *db, const char *key, DbType type, void *to, size_t size, size_t *needed)
{
    return (Error)kernel_call(CALL_DB_GET, (long)db, (long)key, (long)type, (long)to, (long)size,
                              (long)needed);
}

Error db_get_bool(Database *db, const char *key, bool *value)
{
    return get(db, key, DB_BOOL, value, 0, NULL);
}

Error db_get_int(Database *db, const char *key, int64_t *value)
{
    return get(db, key, DB_INT, value, 0, NULL);
}

Error db_get_decimal(Database *db, const char *key, double *value)
{
    return get(db, key, DB_DECIMAL, value, 0, NULL);
}

Error db_get_text(Database *db, const char *key, char *text, size_t size, size_t *needed)
{
    return get(db, key, DB_TEXT, text, size, needed);
}

Error db_get_comment(Database *db, const char *key, char *text, size_t size, size_t *needed)
{
    return (Error)kernel_call(CALL_DB_GET_COMMENT, (long)db, (long)key, (long)text, (long)size,
                              (long)needed, 0);
}

static Error set(Database *db, const char *key, DbType type, const void *from)
{
    return (Error)kernel_call(CALL_DB_SET, (long)db, (long)key, (long)type, (long)from, 0, 0);
}

Error db_set_null(Database *db, const char *key)
{
    return set(db, key, DB_NULL, NULL);
}

Error db_set_bool(Database *db, const char *key, bool value)
{
    return set(db, key, DB_BOOL, &value);
}

Error db_set_int(Database *db, const char *key, int64_t value)
{
    return set(db, key, DB_INT, &value);
}

Error db_set_decimal(Database *db, const char *key, double value)
{
    return set(db, key, DB_DECIMAL, &value);
}

Error db_set_text(Database *db, const char *key, const char *value)
{
    return set(db, key, DB_TEXT, value);
}

Error db_set_empty(Database *db, const char *key, DbType type)
{
    return type == DB_LIST || type == DB_OBJECT ? set(db, key, type, NULL) : ERROR_BAD_REQUEST;
}

Error db_set_comment(Database *db, const char *key, const char *text)
{
    return (Error)kernel_call(CALL_DB_SET_COMMENT, (long)db, (long)key, (long)text, 0, 0, 0);
}

Error db_remove(Database *db, const char *key)
{
    return (Error)kernel_call(CALL_DB_REMOVE, (long)db, (long)key, 0, 0, 0, 0);
}

Error db_move(Database *from, const char *key, Database *to, const char *new_key, bool replace)
{
    return (Error)kernel_call(CALL_DB_MOVE, (long)from, (long)key, (long)to, (long)new_key, replace, 0);
}

Error db_subscribe(Database *db, const char *key, Stream **changes)
{
    return (Error)kernel_call(CALL_DB_SUBSCRIBE, (long)db, (long)key, (long)changes, 0, 0, 0);
}

Error db_keys_start(Database *db, const char *inside, Keys **keys)
{
    return (Error)kernel_call(CALL_DB_KEYS_START, (long)db, (long)inside, (long)keys, 0, 0, 0);
}

Error db_keys_next(Keys *keys, char *name, size_t size, DbValue *value)
{
    return (Error)kernel_call(CALL_DB_KEYS_NEXT, (long)keys, (long)name, (long)size, (long)value, 0, 0);
}

Error db_keys_enter(Keys *keys, Keys **inside)
{
    return (Error)kernel_call(CALL_DB_KEYS_ENTER, (long)keys, (long)inside, 0, 0, 0, 0);
}

void db_keys_end(Keys *keys)
{
    kernel_call(CALL_DB_KEYS_END, (long)keys, 0, 0, 0, 0, 0);
}

/* ---- Blocks ---- */

/* A position goes in two halves, the low one first. */
static long low_half(uint64_t position)
{
    return (long)(uint32_t)position;
}

static long high_half(uint64_t position)
{
    return (long)(uint32_t)(position >> 32);
}

Error block_open(const char *path, unsigned how, Block **block)
{
    return (Error)kernel_call(CALL_BLOCK_OPEN, (long)path, (long)how, (long)block, 0, 0, 0);
}

Error block_from_stream(Stream *stream, Block **block)
{
    return (Error)kernel_call(CALL_BLOCK_FROM_STREAM, (long)stream, (long)block, 0, 0, 0, 0);
}

Error block_close(Block *block)
{
    return (Error)kernel_call(CALL_BLOCK_CLOSE, (long)block, 0, 0, 0, 0, 0);
}

Error block_read(Block *block, uint64_t position, void *to, size_t size, size_t *got)
{
    return (Error)kernel_call(CALL_BLOCK_READ, (long)block, low_half(position), high_half(position),
                              (long)to, (long)size, (long)got);
}

Error block_write(Block *block, uint64_t position, const void *from, size_t size, size_t *written)
{
    return (Error)kernel_call(CALL_BLOCK_WRITE, (long)block, low_half(position), high_half(position),
                              (long)from, (long)size, (long)written);
}

Error block_size(Block *block, uint64_t *size)
{
    return (Error)kernel_call(CALL_BLOCK_SIZE, (long)block, (long)size, 0, 0, 0, 0);
}

Error block_resize(Block *block, uint64_t size)
{
    return (Error)kernel_call(CALL_BLOCK_RESIZE, (long)block, low_half(size), high_half(size), 0, 0, 0);
}

Error block_map(Block *block, void **memory)
{
    return (Error)kernel_call(CALL_BLOCK_MAP, (long)block, (long)memory, 0, 0, 0, 0);
}

/* ---- Files ---- */

Error file_copy(const char *from, const char *to, bool replace)
{
    return (Error)kernel_call(CALL_FILE_COPY, (long)from, (long)to, replace, 0, 0, 0);
}

Error file_move(const char *from, const char *to, bool replace)
{
    return (Error)kernel_call(CALL_FILE_MOVE, (long)from, (long)to, replace, 0, 0, 0);
}

/* ---- Any of them ---- */

Error res_wait(Wait *waits, int count, uint32_t limit_ms)
{
    return (Error)kernel_call(CALL_RES_WAIT, (long)waits, count, (long)limit_ms, 0, 0, 0);
}

Error res_flush(Handle *handle, int *bad_line)
{
    return (Error)kernel_call(CALL_RES_FLUSH, (long)handle, (long)bad_line, 0, 0, 0, 0);
}

Error res_give(Handle *handle, const char *path)
{
    return (Error)kernel_call(CALL_RES_GIVE, (long)handle, (long)path, 0, 0, 0, 0);
}

Error res_info(Handle *handle, ResourceInfo *info)
{
    return (Error)kernel_call(CALL_RES_INFO, (long)handle, (long)info, 0, 0, 0, 0);
}

Error res_lock(Handle *handle, uint32_t limit_ms, bool *last_holder_died)
{
    return (Error)kernel_call(CALL_RES_LOCK, (long)handle, (long)limit_ms, (long)last_holder_died, 0, 0, 0);
}

Error res_unlock(Handle *handle)
{
    return (Error)kernel_call(CALL_RES_UNLOCK, (long)handle, 0, 0, 0, 0, 0);
}
