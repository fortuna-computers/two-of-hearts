/* JSON text to and from values in memory.
 * Full description: doc/internals/database.md */
#ifndef JSON_H
#define JSON_H

#include "resolver/db-node.h"

/* The largest text, in both directions. */
#define DB_TEXT_MAX (1024 * 1024)

/* Always leaves keep_free bytes of memory free. bad_line: from 1, for ERROR_BAD_TEXT; otherwise 0. */
Error json_read(const char *text, size_t size, size_t keep_free, Node **root, int *bad_line);

/* The text, to be freed, without a final zero. The comments are left out. ERROR_NOT_SUPPORTED: a decimal
 * that is infinite or not a number. */
Error json_write(const Node *root, char **text, size_t *size);

#endif
