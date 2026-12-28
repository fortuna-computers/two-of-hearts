/* The values of a database, and the changes made to them.
 * Full description: doc/internals/resolver.md */
#ifndef DB_VALUE_H
#define DB_VALUE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"

typedef struct Resource Resource;

typedef enum { DB_NULL, DB_BOOL, DB_INT, DB_DECIMAL, DB_TEXT, DB_LIST, DB_OBJECT } DbType;

typedef struct {
    DbType type;
    bool boolean;
    int64_t integer;
    double decimal;
    char *text; /* memory of who asks. With text_size 0 it isn't written */
    size_t text_size;
} DbValue;

/* `get` answers with a text. ERROR_BAD_REQUEST if it and its zero don't fit; text_size is then what
 * they need. */
Error db_value_set_text(DbValue *value, const char *text);

typedef enum { DB_SET = 1, DB_REMOVE, DB_MOVE, DB_COMMENT } DbAction;

/* One of the changes of `update`. What is special in keys: see db-key.h. */
typedef struct {
    DbAction action; /* 0 ends the list */
    const char *key;
    DbValue value;       /* DB_SET. DB_LIST or DB_OBJECT: an empty one. DB_COMMENT: its text is the
                          * comment of the key, and NULL removes it */
    Resource *to;        /* DB_MOVE: the folder it goes to, of the same device. Maybe the same */
    const char *new_key; /* DB_MOVE */
    bool replace;        /* DB_MOVE: may take the place of another */
} DbChange;

#endif
