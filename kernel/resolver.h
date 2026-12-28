/* Finds what a path leads to, whichever module has it.
 * Full description: doc/internals/resolver.md */
#ifndef RESOLVER_H
#define RESOLVER_H

#include "view.h"

/* Before any module adds a path, and before drivers_start. */
void resolver_init(void);

/* From now on `what` is at this path, such as "/dev/audio", at any depth but not inside another
 * one's. Both stay for ever, also after resolver_remove. A mistake is a kernel crash. */
void resolver_add(const char *path, const Row *what);

/* What was found there before may still be in use. */
void resolver_remove(const char *path);

/* Follows all links. ERROR_FILE_NOT_FOUND, ERROR_FILE_NOT_FOLDER, ERROR_FILE_BAD_NAME (also a path
 * that doesn't begin with "/" or is too long), ERROR_FILE_TOO_MANY_LINKS, or what the volume or
 * the module answered. After an error found->what is NULL. From threads only. */
Error resolver_find(const char *path, Found *found);

#endif
