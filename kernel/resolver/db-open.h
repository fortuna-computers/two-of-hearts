/* An open database, for the files that have its calls: database.c, db-keys.c, db-move.c,
 * subscriptions.c, stream.c and draft.c.
 * Full description: doc/internals/database.md */
#ifndef DB_OPEN_H
#define DB_OPEN_H

#include <stdatomic.h>

#include "database.h"
#include "platform.h"
#include "resolver/db-overlay.h"

typedef struct Move Move;

/* The locks, always in this order: that of a Keys, the Database's or a Draft's, places_updating (several in the order
 * of their addresses), and those of the resolver. A function of a module runs without the last ones. */
struct Database {
    OpenResource *open;
    bool can_write, is_file;
    atomic_uint users; /* who opened it, each Keys, and each subscription */
    Lock lock;         /* held during each call */
    Overlay overlay;
    Move *moves; /* what the changes need of other databases, in their order */
};

void database_hold(Database *db);
void database_release(Database *db);

/* Around what a call asks of the resource, with the lock. After an error there is no end. */
Error database_begin(Database *db, Resource **resource);
void database_end(Database *db);

/* Can a database that isn't a file keep this value or comment? */
Error database_check_module_change(const Resource *module, const DbChange *change);

/* ---- db-move.c. With the lock ---- */

/* Around a flush, after moves_send: nobody else updates this resource, nor the folders that something moves to. */
void moves_lock(const Database *db);
void moves_unlock(const Database *db);

/* Gives the values that go to other databases to them, one at a time and without the lock of this one, since the
 * update of one may use the other: /settings/editor is kept in /sd/settings/editor. What they took isn't
 * sent again. ERROR_GONE, and nothing is sent: this database went away. */
Error moves_send(Database *db);

void moves_empty(Database *db);

#endif
