/* What was changed in an open database and not flushed: the list of changes for `update`, and the values
 * as they will be. Only for database.c; it has no lock.
 * Full description: doc/internals/database.md */
#ifndef DB_OVERLAY_H
#define DB_OVERLAY_H

#include "resolver/db-memory.h"

/* The keys and texts are its own. */
typedef struct {
    DbChange *items; /* one with the action 0 comes after the last; NULL if there is none */
    size_t count, capacity;
} ChangeList;

/* All zeros: nothing changed. */
typedef struct {
    ChangeList changes;
    MemoryDatabase *values; /* the first-level keys that a change touched, whole; or NULL */
    Node *removed;          /* an object with the names of those that were removed; or NULL */
    bool whole;             /* values has all of the database */
} Overlay;

static inline bool overlay_is_empty(const Overlay *o)
{
    return o->changes.count == 0;
}

/* Forgets all, and frees its memory. */
void overlay_empty(Overlay *o);

/* Makes a DB_SET, DB_REMOVE or DB_COMMENT here. After an error nothing changed. Asks the resource for
 * the values around it. */
Error overlay_change(Overlay *o, Resource *resource, const DbChange *change);

/* As the functions of a resource with the same names, with the changes made. */
Error overlay_get(const Overlay *o, Resource *resource, const char *key, DbValue *value);
Error overlay_get_comment(const Overlay *o, Resource *resource, const char *key, char *text,
                          size_t size, size_t *needed);

/* Is this error only a text that doesn't fit in `size` bytes? */
static inline bool db_text_is_cut(Error e, const DbValue *value, size_t size)
{
    return e == ERROR_BAD_REQUEST && value->type == DB_TEXT && value->text_size > size;
}

#endif
