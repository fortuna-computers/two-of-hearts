/* What differs between two versions of the values of a database. It knows only Node.
 * Full description: doc/internals/database.md */
#ifndef DB_COMPARE_H
#define DB_COMPARE_H

#include "resolver/db-node.h"

/* What turns `before` into `after`, as a list that ends with { 0 }; NULL if nothing. comments:
 * also DB_COMMENT. The order of the names in an object isn't compared. ERROR_NOT_SUPPORTED: the roots
 * have different types. After an error *changes is NULL. */
Error db_compare(const Node *before, const Node *after, bool comments, DbChange **changes);

/* Can be NULL. */
void db_changes_free(DbChange *changes);

#endif
