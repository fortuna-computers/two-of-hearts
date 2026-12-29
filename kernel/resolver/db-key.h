/* The keys of databases: names with "/" between them, such as "players/1/name". Inside a name, "~0" is
 * a "~" and "~1" a "/"; an empty name is "~2".
 * Full description: doc/internals/database.md */
#ifndef DB_KEY_H
#define DB_KEY_H

#include <stdbool.h>
#include <stddef.h>

#include "error.h"

/* Reads the first name of *key, and moves *key after it: NULL after the last. As many bytes as the key
 * has, with its zero, are always enough for it. ERROR_BAD_REQUEST: it doesn't fit, an empty part, or
 * another "~". */
Error db_key_next(const char **key, char *name, size_t size);

/* Is all of it written right? "" is. NULL isn't. */
bool db_key_is_valid(const char *key);

/* Writes a name as a part of a key, with a final zero. Returns the bytes it needs, that zero included;
 * if they are more than size, what was written is no use. */
size_t db_key_write(const char *name, char *key, size_t size);

/* The key of a name inside another key, "" for the root. To be freed; NULL without memory. */
char *db_key_inside(const char *parent, const char *name);

#endif
