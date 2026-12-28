/* TOML 1.0 text to and from values in memory, with the comments.
 * Full description: doc/internals/database.md */
#ifndef TOML_H
#define TOML_H

#include "resolver/db-node.h"

/* Always leaves keep_free bytes of memory free. bad_line: from 1, for ERROR_BAD_TEXT; otherwise 0. */
Error toml_read(const char *text, size_t size, size_t keep_free, Node **root, int *bad_line);

/* The text, to be freed, without a final zero. ERROR_NOT_SUPPORTED: a null, or a root that isn't an
 * object, such as one that came from JSON. */
Error toml_write(const Node *root, char **text, size_t *size);

#endif
