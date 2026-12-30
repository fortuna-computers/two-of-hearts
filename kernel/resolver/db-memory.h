/* A database whose values are in memory. It knows nothing of resources, paths or programs.
 * Full description: doc/internals/database.md */
#ifndef DB_MEMORY_H
#define DB_MEMORY_H

#include "resolver/db-node.h"
#include "resolver/resource.h"

typedef struct MemoryDatabase MemoryDatabase;

/* Takes the node; NULL: an empty object. NULL without memory, and then the node is freed. */
MemoryDatabase *db_memory_create(Node *root);
void db_memory_free(MemoryDatabase *db);

/* The values as they are now, until the next change. Only for who makes the changes. */
const Node *db_memory_root(const MemoryDatabase *db);

/* As the functions of a Resource with the same names. Any number at once, also during an update. The
 * names in a list are its positions. */
Error db_memory_list(MemoryDatabase *db, const char *inside, Names *names);
Error db_memory_get(MemoryDatabase *db, const char *key, DbValue *value);

/* An empty text if there is none. ERROR_BAD_REQUEST: it and its zero don't fit in size. *needed, which
 * can be NULL, is what they need. */
Error db_memory_get_comment(MemoryDatabase *db, const char *key, char *text, size_t size,
                            size_t *needed);

/* All the changes, or none. One update at a time. */
Error db_memory_update(MemoryDatabase *db, const DbChange *changes);

/* update in two halves, so that a file can be saved between them: *next has the new values, and is
 * then given to accept or to drop. Meanwhile others see the old values. */
Error db_memory_prepare(MemoryDatabase *db, const DbChange *changes, Node **next);
void db_memory_accept(MemoryDatabase *db, Node *next);
void db_memory_drop(MemoryDatabase *db, Node *next);

#endif
