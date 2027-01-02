/* What the files of `db` share. What it does: doc/user/db.md */
#ifndef DB_H
#define DB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "res2h/res2h.h"

/* ---- values.c ---- */

typedef struct Value Value;
struct Value {
    char *name; /* NULL in a list, and in the root */
    DbType type;
    bool boolean;
    int64_t integer;
    double decimal;
    char *text;
    Value *items; /* of a list or object */
    size_t count;
};

/* What is at a key, "" for all, with all that is inside it. It is to be freed, also after an error. */
Error value_read(Database *db, const char *key, Value *value);
void value_free(Value *value);

/* Sets a key to what this word says. The value keeps its type, and that of a new one is by how the word looks. If *wanted
 * isn't NULL after it, the word doesn't fit, and it says what the value must be. */
Error value_set_word(Database *db, const char *key, const char *word, const char **wanted);

/* ---- toml.c ---- */

/* Whether TOML can write it: it has no null. The root must also be an object. */
bool toml_can_write(const Value *value);
void toml_write_document(const Value *root);

/* A single value that isn't a list or object, as it is written after "=". A null is `null`. */
void toml_write_simple(const Value *value);

#endif
