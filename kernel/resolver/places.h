/* What is registered, and what is open of it. Only for the resolver. */
#ifndef PLACES_H
#define PLACES_H

#include "part.h"
#include "resolver.h"
#include "resolver/db-file.h"
#include "resolver/mapping.h"

/* Opens what is at a clean path ("" is "/"), without following any link. *from is the length of the
 * path of who has it: what is after it is inside the module. */
Error places_open(const char *path, unsigned how, OpenResource **open, size_t *from);

/* The same for a resource of the resolver's own, new, which ends with the device of `beside`: its close is
 * then called as any other. ERROR_GONE: that device is gone already. */
Error places_open_beside(OpenResource *beside, Resource *resource, OpenResource **open);

/* Held around each update of what is open: one at a time for each resource. Taken before
 * resolver_begin. */
Lock *places_updating(OpenResource *open);

/* Who is reading and who is writing it: one at a time, see waits.h. It stays while it is open. */
typedef struct {
    bool reading, writing;
} Turns;
Turns *places_turns(OpenResource *open);

/* Its values, if it is a file that somebody has open as a database; or NULL. Only for db-file.c and
 * bytes.c, under places_updating, or by who uses them. */
FileDatabase **places_database(OpenResource *open);

/* The Streams and Blocks that may write to it and have no Draft. While there is any, a file can't become a
 * database. Under places_updating. */
unsigned *places_writers(OpenResource *open);

/* What is mapped of it. It stays until the last user closes it, also without the device. */
Mapping *places_mapping(OpenResource *open);

/* Whether the last one that held its lock ended without giving it back, and nobody was told yet. It is
 * forgotten when the last user closes it. Only for process/locks.c, whose lock covers it. */
bool *places_holder_died(OpenResource *open);

/* One more user of what is open already, who closes it with resolver_close. */
void places_hold(OpenResource *open);

/* Do both belong to the same device, which is still there? */
bool places_same_device(const OpenResource *one, const OpenResource *other);

/* The action find: says what is at a path, and where its links lead. */
Error paths_find(Part *part, const ValueData *arguments, char *answer, size_t size);

/* The action get: says what a key of a database or folder has. */
Error database_show(Part *part, const ValueData *arguments, char *answer, size_t size);

/* The action read: takes what a stream has now. */
Error stream_read_action(Part *part, const ValueData *arguments, char *answer, size_t size);

#endif
