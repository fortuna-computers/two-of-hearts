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

/* Removes all, and nobody can create or find anything there any more. Its streams that aren't pipes, and
 * its folders, give ERROR_GONE to who has them open; the rest goes on until its last user closes it. Once:
 * the owner uses it no more after this. */
void created_folder_end(CreatedFolder *folder);

/* inside: the path in it; "" is the folder itself. For an `open` of the resolver, which takes turns with
 * `close`: all of one Place. ERROR_NOT_SUPPORTED: OPEN_CREATE or OPEN_NEW of what isn't there. */
Error created_folder_open(CreatedFolder *folder, const char *inside, unsigned how,
                          Resource **resource);

/* Registers /shared, empty, and the part "ipc". Before drivers_start. */
void ipc_init(void);

#endif
