/* res2h, the resource library: opens, reads, changes and closes what is at a path, as a stream, a block or a
 * database. Full description: doc/developer/res2h.md
 *
 * In all of these: `how` is OPEN_READ or OPEN_WRITE, and with the second also OPEN_CREATE, OPEN_NEW, OPEN_EMPTY or
 * OPEN_END. limit_ms is how long it may wait: 0 only tries, FOREVER has no limit. After an error, what was to be
 * opened is NULL. */
#ifndef RES2H_H
#define RES2H_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"
#include "program-types.h" /* Stream, Block, Database, Keys, Handle, DbValue, OPEN_READ, FOREVER and the like */
#include "wait.h"          /* Wait, for res2h_wait */

/* The library exports what is declared from here on, and nothing else of its own. */
#pragma GCC visibility push(default)

/* ---- Opening and closing ---- */

Error res2h_stream_open(const char *path, unsigned how, Stream **stream, uint32_t limit_ms);
Error res2h_stream_close(Stream *stream);

Error res2h_block_open(const char *path, unsigned how, Block **block);
Error res2h_block_from_stream(Stream *stream, Block **block); /* only of a file */
Error res2h_block_close(Block *block);

/* bad_line can be NULL: with ERROR_BAD_TEXT, the line that isn't valid, from 1. */
Error res2h_db_open(const char *path, unsigned how, Database **db, int *bad_line, uint32_t limit_ms);
Error res2h_db_close(Database *db); /* saves the changes; after an error they are lost */

/* What the parent program handed over, such as "input". The same each time, and to be closed once. */
Error res2h_get_inherited_stream(const char *label, Stream **stream);
Error res2h_get_inherited_block(const char *label, Block **block);
Error res2h_get_inherited_database(const char *label, Database **db);

/* Gives something open to a program that already runs: puts it under this new name in a `shared` folder, where the
 * first program that opens the path takes it. The handle stays, and is closed as always. */
Error res2h_give(Handle *handle, const char *path);

/* ---- As a stream ---- */

/* Waits for the first byte, or a message, and gives what there is. got can be NULL. ERROR_STREAM_END: no more. */
Error res2h_stream_read(Stream *stream, void *to, size_t size, size_t *got, uint32_t limit_ms);

/* The same, with who sent the message, or "". sender_size: at least SENDER_SIZE. */
Error res2h_stream_read_from(Stream *stream, void *to, size_t size, size_t *got, char *sender, size_t sender_size,
                             uint32_t limit_ms);

/* Returns when all is in. written, which can be NULL, is how much went in, also after an error. */
Error res2h_stream_write(Stream *stream, const void *from, size_t size, size_t *written, uint32_t limit_ms);

/* Only in files: where the next read or write begins. position can be NULL. */
Error res2h_stream_move(Stream *stream, int64_t distance, MoveFrom from, uint64_t *position);

/* ---- As a block ---- */

/* Fewer bytes than asked, or 0: the end. got can be NULL. */
Error res2h_block_read(Block *block, uint64_t position, void *to, size_t size, size_t *got);

/* All of it. position: also AT_END. written can be NULL. */
Error res2h_block_write(Block *block, uint64_t position, const void *from, size_t size, size_t *written);
Error res2h_block_size(Block *block, uint64_t *size);
Error res2h_block_resize(Block *block, uint64_t size); /* what is new is zeros */
Error res2h_block_map(Block *block, void **memory);    /* all of it in memory, until the close */

/* ---- As a database ---- */

/* After an error the variable is as it was. ERROR_NOT_FOUND: no such key. ERROR_WRONG_TYPE. */
Error res2h_db_get_type(Database *db, const char *key, DbType *type);
Error res2h_db_get_bool(Database *db, const char *key, bool *value);
Error res2h_db_get_int(Database *db, const char *key, int64_t *value);
Error res2h_db_get_decimal(Database *db, const char *key, double *value); /* also a whole number */

/* ERROR_BAD_REQUEST: it doesn't fit. *needed, which can be NULL, is how many bytes it needs, with the zero. */
Error res2h_db_get_text(Database *db, const char *key, char *text, size_t size, size_t *needed);
Error res2h_db_get_comment(Database *db, const char *key, char *text, size_t size, size_t *needed);

/* Others see a change after res2h_flush or res2h_db_close. */
Error res2h_db_set_null(Database *db, const char *key); /* only in JSON */
Error res2h_db_set_bool(Database *db, const char *key, bool value);
Error res2h_db_set_int(Database *db, const char *key, int64_t value);
Error res2h_db_set_decimal(Database *db, const char *key, double value);
Error res2h_db_set_text(Database *db, const char *key, const char *value);
Error res2h_db_set_empty(Database *db, const char *key, DbType type); /* DB_LIST or DB_OBJECT */
Error res2h_db_set_comment(Database *db, const char *key, const char *text); /* NULL removes it */

Error res2h_db_remove(Database *db, const char *key);
Error res2h_db_move(Database *from, const char *key, Database *to, const char *new_key, bool replace);
void res2h_db_undo(Database *db); /* forgets what wasn't saved */

/* Going through the values. inside: the key of a list or object; "" for all. */
Error res2h_db_keys_start(Database *db, const char *inside, Keys **keys);

/* ERROR_KEYS_END: no more. name can be NULL. value->text and value->text_size, your memory for a text, must be set
 * before. */
Error res2h_db_keys_next(Keys *keys, char *name, size_t size, DbValue *value);
Error res2h_db_keys_enter(Keys *keys, Keys **inside); /* into the list or object given last */
void res2h_db_keys_end(Keys *keys);

/* A stream with one empty message when the key, or anything inside it, was changed since the last read. */
Error res2h_db_subscribe(Database *db, const char *key, Stream **changes);

/* ---- By path, with nothing open ---- */

/* Of files, links and folders, with all that is in them; moving also renames. `to` is the whole new path. They return
 * when done. replace: a file or link may take the place of a file or link, and a folder that of an empty one. */
Error res2h_move(const char *from, const char *to, bool replace);
Error res2h_copy(const char *from, const char *to, bool replace);

/* Of whatever its folder lets go. A link goes, not what it leads to; a folder must be empty. */
Error res2h_remove(const char *path);

/* ---- Any open resource ---- */

/* The handle of a stream, block or database, for the functions below. */
#define HANDLE(x) _Generic((x), Stream *: (Handle *)(x), Block *: (Handle *)(x), Database *: (Handle *)(x))

typedef enum { RES2H_STREAM, RES2H_BLOCK, RES2H_DATABASE } Res2hType;

typedef struct {
    Res2hType type;   /* a file is a block, and a folder a database */
    uint64_t size;    /* bytes; 0 for what has none */
    char *path;       /* before: your memory for the full path, or NULL */
    size_t path_size; /* before: how much fits there. After: what the path and its zero need */
} Res2hInfo;

Error res2h_info(Handle *handle, Res2hInfo *info);

/* The same, of what is at a path, without opening it. Links are followed. info->path gets the path as it was given.
 * So only what a folder lists has it. */
Error res2h_info_at(const char *path, Res2hInfo *info);

/* Whether res2h_info_at is OK. */
bool res2h_exists(const char *path);

/* Until one of these streams is ready, and marks all that are. At most 64; with none it is a sleep, which ends with
 * ERROR_TIME_LIMIT. */
Error res2h_wait(Wait *waits, int count, uint32_t limit_ms);

/* Saves now. bad_line as in res2h_db_open. */
Error res2h_flush(Handle *handle, int *bad_line);

/* For this thread; it only keeps out who asks for it too. last_holder_died can be NULL. */
Error res2h_lock(Handle *handle, uint32_t limit_ms, bool *last_holder_died);
Error res2h_unlock(Handle *handle);

/* Such as "not answering"; never NULL. */
const char *res2h_error_text(Error error);

/* ---- Creating ---- */

/* Of a stream. All zeros is each message or byte to one reader, with a queue of 4096 bytes. */
typedef struct {
    bool to_everyone; /* each message goes to all readers, not to one */
    bool pipe;        /* ends with its last writer; not with to_everyone */
    bool keep;        /* a new reader starts with what is still kept; only with to_everyone */
    size_t message;   /* the largest; 0: plain bytes */
    size_t queue;     /* bytes that it holds; 0: 4096 */
} StreamOptions;

/* Only in /shared, or in a program's own `shared`. Files are created by opening them. ERROR_FILE_EXISTS: something has
 * the name. ERROR_NOT_SUPPORTED: a folder of files. options can be NULL: all zeros. */
Error res2h_create_stream(const char *path, const StreamOptions *options);
Error res2h_create_block(const char *path, uint64_t size); /* 0: only a lock */
Error res2h_create_database(const char *path);

#pragma GCC visibility pop

#endif
