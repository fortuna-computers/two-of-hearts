/* What was changed in an open database and not flushed: the list of changes for `update`, and the values
 * as they will be. Only for the files of databases, and the list of changes for who makes one; it has no lock.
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

/* A copy of this change, at the end. */
Error changes_add(ChangeList *list, const DbChange *change);
void changes_free(ChangeList *list);

/* Forgets all, and frees its memory. */
void overlay_empty(Overlay *o);

/* Of an unchanged one: makes it an empty object without comments, and asks the resource for nothing. After
 * an error nothing changed. */
Error overlay_start_empty(Overlay *o);

/* Before a DB_MOVE, of any kind: ERROR_BAD_REQUEST if the new key is written wrong, or one of the two is
 * empty. */
Error overlay_check_move(const DbChange *change);

/* Makes a change here; a DB_MOVE is inside the resource. After an error nothing changed. Asks the
 * resource for the values around it. */
Error overlay_change(Overlay *o, Resource *resource, const DbChange *change);

/* The same for a DB_MOVE to another folder of the device: here the key is only removed. */
Error overlay_move_out(Overlay *o, Resource *resource, const DbChange *change);

/* Adds the changes that would make this value and all that is inside it, with the same keys. */
Error overlay_copy(const Overlay *o, Resource *resource, const char *key, ChangeList *copy);

/* All the values with their comments, as a tree, to be freed. After an error *root is NULL. */
Error overlay_copy_tree(const Overlay *o, Resource *resource, Node **root);

/* As the functions of a resource with the same names, with the changes made. */
Error overlay_get(const Overlay *o, Resource *resource, const char *key, DbValue *value);
Error overlay_get_comment(const Overlay *o, Resource *resource, const char *key, char *text,
                          size_t size, size_t *needed);

/* The module's names come first, then the new ones. The details are missing for names that were changed
 * here. */
Error overlay_list(const Overlay *o, Resource *resource, const char *inside, Names *names);

/* Did no change touch the first name of this key? */
bool overlay_is_untouched(const Overlay *o, const char *key);

/* Is this error only a text that doesn't fit in `size` bytes? */
static inline bool db_text_is_cut(Error e, const DbValue *value, size_t size)
{
    return e == ERROR_BAD_REQUEST && value->type == DB_TEXT && value->text_size > size;
}

#endif
