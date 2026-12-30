/* The calls of databases, on what is at a path. Everybody sees a change after its flush; before it, only
 * who reads through the same Database.
 * Full description: doc/internals/database.md */
#ifndef DATABASE_H
#define DATABASE_H

#include "resolver.h"
#include "stream.h"

/* An open database or folder. Several threads can use it, and then share its changes. */
typedef struct Database Database;

/* how: as resolver_open, without OPEN_END; OPEN_EMPTY is only for files, and happens at the flush. A file is
 * JSON if its name ends in .json, and otherwise TOML; all who open it share its values, and a flush saves
 * it whole. ERROR_WRONG_TYPE: a stream or block. ERROR_FILE_BEING_WRITTEN: somebody writes to the file as text.
 * ERROR_FILE_OPEN: it is mapped. ERROR_BAD_TEXT: *bad_line is where, from 1, or else 0; bad_line can be NULL. The limit, as in
 * stream.h, is for what takes long to open. After an error *db is NULL. */
Error db_open(const char *path, unsigned how, Database **db, int *bad_line, uint32_t limit_ms);

/* Flushes, and always closes: an error means that the changes are lost. */
Error db_close(Database *db);

/* Gives the module all the changes, which it takes or refuses. After an error they are kept, for
 * another try. Also what the module refuses comes from here, not from the call that set it. */
Error db_flush(Database *db);

/* Forgets the changes that weren't flushed. */
void db_undo(Database *db);

/* Closes without saving: the program crashed. */
void db_abandon(Database *db);

/* As stream_info. Of a folder, what the folder that it is in tells of it; of a file, what is saved. */
Error db_info(Database *db, Details *details);

/* As stream_resource. */
OpenResource *database_resource(const Database *db);

/* After any error the variable is as it was. ERROR_NOT_FOUND: no such key. ERROR_WRONG_TYPE. */
Error db_get_type(Database *db, const char *key, DbType *type);
Error db_get_bool(Database *db, const char *key, bool *value);
Error db_get_int(Database *db, const char *key, int64_t *value);
Error db_get_decimal(Database *db, const char *key, double *value); /* also a whole number */

/* ERROR_BAD_REQUEST: the text and its zero don't fit, and nothing was written. *needed is how many bytes
 * they need, also then; needed can be NULL. An empty text if there is no comment. */
Error db_get_text(Database *db, const char *key, char *text, size_t size, size_t *needed);
Error db_get_comment(Database *db, const char *key, char *text, size_t size, size_t *needed);

/* A new key is created, but not what it is in: ERROR_NOT_FOUND. ERROR_FILE_READ_ONLY: opened to read, or
 * it can't be changed at all. */
Error db_set_null(Database *db, const char *key); /* only in a JSON file; or else ERROR_NOT_SUPPORTED */
Error db_set_bool(Database *db, const char *key, bool value);
Error db_set_int(Database *db, const char *key, int64_t value);
Error db_set_decimal(Database *db, const char *key, double value);
Error db_set_text(Database *db, const char *key, const char *value);
Error db_set_empty(Database *db, const char *key, DbType type); /* DB_LIST or DB_OBJECT */

/* NULL removes it. ERROR_NOT_SUPPORTED: this database keeps none. */
Error db_set_comment(Database *db, const char *key, const char *text);

/* With all that is inside it. */
Error db_remove(Database *db, const char *key);

/* Gives a value another key, in the same database or folder, or in `to`. It happens at the flush of
 * `from`, for both sides; `to` needs no flush, and can be closed before. replace: may take the place of
 * another; without it, that is ERROR_FILE_EXISTS, from here or from the flush. ERROR_NOT_SUPPORTED:
 * between folders of two devices, or a folder and another database. */
Error db_move(Database *from, const char *key, Database *to, const char *new_key, bool replace);

/* ---- Only for the kernel ---- */

typedef struct Node Node; /* resolver/db-node.h */

/* Any change, as the calls above make it. A DB_MOVE is inside this database, and its `to` isn't used. */
Error db_change(Database *db, const DbChange *change);

/* All the values with their comments, to be freed with node_free. After an error *root is NULL. */
Error db_copy(Database *db, Node **root);

/* ---- Hearing of changes ---- */

/* A stream that has one message, which is empty, when this key or anything inside it was changed since the
 * last read; "": anything at all. Subscribe first, and read the values after. The key needs not exist. It
 * goes on after db_close, until stream_close. ERROR_BAD_REQUEST: the key is written wrong. After an error
 * *changes is NULL. */
Error db_subscribe(Database *db, const char *key, Stream **changes);

/* ---- Going through the values ---- */

/* The place in the values of a list, object or folder. Threads can share one: each value goes to one of
 * them. */
typedef struct Keys Keys;

/* inside: the key of a list or object; "" for all. It goes on after db_close. ERROR_WRONG_TYPE: a simple
 * value. After an error *keys is NULL. */
Error db_keys_start(Database *db, const char *inside, Keys **keys);
void db_keys_end(Keys *keys);

/* The next value, and its name, without "~0" or "~1"; in a list, its position. name can be NULL. text and
 * text_size of the value are the caller's memory for a text, and stay as they are.
 * ERROR_KEYS_END: there are no more. ERROR_BAD_REQUEST: something doesn't fit, and the next call gives the
 * same value. text_size is then what it needs: the text if type is DB_TEXT, or else the name. */
Error db_keys_next(Keys *keys, char *name, size_t size, DbValue *value);

/* Into the list or object that db_keys_next gave last, with a place of its own. ERROR_BAD_REQUEST: it
 * gave none yet. ERROR_WRONG_TYPE: a simple value. */
Error db_keys_enter(Keys *keys, Keys **inside);

#endif
