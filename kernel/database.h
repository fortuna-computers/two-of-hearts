/* The calls of databases, on what is at a path. Everybody sees a change after its flush; before it, only
 * who reads through the same Database.
 * Full description: doc/internals/database.md */
#ifndef DATABASE_H
#define DATABASE_H

#include "resolver.h"

/* An open database or folder. Several threads can use it, and then share its changes. */
typedef struct Database Database;

/* how: OPEN_READ or OPEN_WRITE. ERROR_WRONG_TYPE: a stream or block. ERROR_NOT_SUPPORTED: a file, for
 * now. bad_line: can be NULL; always 0 for now. limit_ms: no effect yet. After an error *db is NULL. */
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
Error db_set_null(Database *db, const char *key); /* ERROR_NOT_SUPPORTED, for now */
Error db_set_bool(Database *db, const char *key, bool value);
Error db_set_int(Database *db, const char *key, int64_t value);
Error db_set_decimal(Database *db, const char *key, double value);
Error db_set_text(Database *db, const char *key, const char *value);
Error db_set_empty(Database *db, const char *key, DbType type); /* DB_LIST or DB_OBJECT */

/* NULL removes it. ERROR_NOT_SUPPORTED: this database keeps none. */
Error db_set_comment(Database *db, const char *key, const char *text);

/* With all that is inside it. */
Error db_remove(Database *db, const char *key);

#endif
