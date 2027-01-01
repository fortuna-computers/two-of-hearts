/* What programs create to communicate: streams, blocks, databases and ptys, by name, in folders. Those of
 * /shared stay until somebody removes them, or a restart.
 * Full description: doc/internals/ipc.md */
#ifndef IPC_H
#define IPC_H

#include "resolver/resource.h"

/* A folder with what was created in it, and in the folders inside. Of one owner. */
typedef struct CreatedFolder CreatedFolder;

/* NULL: no memory. */
CreatedFolder *created_folder_new(void);

/* Without locks, since it closes what was given and nobody took. Removes all, and nobody can create or find anything there any more. Its streams that aren't pipes, and
 * its folders, give ERROR_GONE to who has them open; the rest goes on until its last user closes it. Once:
 * the owner uses it no more after this. */
void created_folder_end(CreatedFolder *folder);

/* inside: the path in it; "" is the folder itself. For an `open` of the resolver, which takes turns with
 * `close`: all of one Place. ERROR_NOT_SUPPORTED: OPEN_CREATE or OPEN_NEW of what isn't there. */
Error created_folder_open(CreatedFolder *folder, const char *inside, unsigned how,
                          Resource **resource);

/* ---- Giving something open (res_give) ---- */

/* What somebody put in a folder, which stays open by it until another takes it. This module doesn't know what
 * it is. It belongs to who gave it until created_folder_give says OK. */
typedef struct GivenThing GivenThing;
struct GivenThing {
    ResourceType opens_as; /* RESOURCE_STREAM, RESOURCE_BLOCK or RESOURCE_DATABASE */
    /* Nobody took it: closes and frees it. Without locks of this module, but without `save` inside the update of a
     * folder, so that a database must not be saved then. */
    void (*end)(GivenThing *thing, bool save);
    GivenThing *next; /* only for this module */
};

/* Puts it in a folder, which is open, as a resource of type RESOURCE_GIVEN. After an error it is still the
 * caller's. ERROR_NOT_SUPPORTED: not a folder of this module, or that of a pty. ERROR_FILE_EXISTS,
 * ERROR_FILE_BAD_NAME, ERROR_NO_MEMORY; ERROR_GONE: the owner ended; ERROR_FILE_NOT_FOUND: the folder was
 * removed. */
Error created_folder_give(Resource *folder, const char *name, GivenThing *thing);

/* Takes it, with its name. resource: of type RESOURCE_GIVEN, and open. accept says whether it may be taken; it
 * runs with the lock of this module, and after its error, which is returned, the thing stays there. After OK the
 * thing is the caller's. ERROR_FILE_NOT_FOUND: another was faster, or it was removed. */
Error created_given_take(Resource *resource, Error (*accept)(GivenThing *thing, void *arg), void *arg);

/* ---- */

/* Registers /shared, empty, and the part "ipc". Before drivers_start. */
void ipc_init(void);

#endif
