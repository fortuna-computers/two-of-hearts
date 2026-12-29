/* Who wants to hear of changes in a database or folder. Only for the resolver.
 * Full description: doc/internals/database.md "Hearing of changes" */
#ifndef SUBSCRIPTIONS_H
#define SUBSCRIPTIONS_H

#include "database.h"

void subscriptions_init(void);

/* After an `update` that worked, by who called it: tells those who care about these changes. With
 * places_updating, and between resolver_begin and resolver_end. */
void subscriptions_tell(Resource *resource, const DbChange *changes);

/* In stream.c: a stream, only to read, of what is open already. It closes `open`, and it is one more user
 * of the database. After an error it did neither. */
Error stream_create(OpenResource *open, const Resource *resource, Database *database, Stream **stream);

#endif
