/* How the files of this folder let kshell look at their lists, also after a crash: then no lock is taken, since
 * whoever holds it may never run again, and nothing is read before it is checked. Only for this folder. */
#ifndef LOOK_H
#define LOOK_H

#include <stdbool.h>
#include <stddef.h>

#include "platform.h"
#include "process.h"

#define LOOK_MOST 10000 /* items of a list, after a crash: a damaged one may be a circle */

/* False: it wasn't taken, because of a crash. look_unlock gets the answer. */
bool look_lock(Lock *l);
void look_unlock(Lock *l, bool locked);

/* Along one list: .left is how many items it can have. */
typedef struct {
    size_t left;
    bool damaged;
} LookWalk;

/* Whether this item is there and can be read. False at the end of the list, where item is NULL, and where the
 * list is damaged, which only a crash can do. */
bool look_at(LookWalk *walk, const void *item, size_t size);

/* Copies it, or "..." and its end, which begins at the start of a character. False: it can't be read, or after a
 * crash has no end. */
bool look_path(char to[LOOK_PATH_SIZE], const char *path);

#endif
