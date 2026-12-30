/* The two layers of a database of settings, the defaults and what the user changed: putting them together, and
 * finding what a change of the whole is in the user's layer. It knows only trees of values, and nothing of files,
 * paths or locks.
 * Full description: doc/internals/settings.md */
#ifndef LAYERS_H
#define LAYERS_H

#include "resolver/db-node.h"
#include "resolver/db-overlay.h" /* ChangeList */

/* Both are objects. A new tree: key by key at all levels, and what isn't an object in both comes whole from
 * the user. NULL without memory. */
Node *layers_combine(const Node *defaults, const Node *user);

/* From changes of the combination, made one after the other, to those of the user's layer that give the same;
 * none if there is nothing to do. *translated is empty before, and after an error. ERROR_NOT_SUPPORTED: the root
 * would stop being an object. Any other: as db_memory_update. */
Error layers_translate(const Node *defaults, const Node *user, const DbChange *changes, ChangeList *translated);

#endif
