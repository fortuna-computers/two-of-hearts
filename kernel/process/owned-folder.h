/* The `shared` of a program or of one of its threads, in /proc: what was created there ends with it. Only for
 * the files of this folder.
 * Full description: doc/internals/process.md, "shared" */
#ifndef OWNED_FOLDER_H
#define OWNED_FOLDER_H

#include "ipc.h"

/* All zeros at the start. Needs the lock of the list of programs. */
typedef struct {
    CreatedFolder *folder; /* NULL: nobody has opened it yet, so it takes no memory */
    bool ended;
} OwnedFolder;

/* For an `open` of /proc. ending: its owner makes none any more. ERROR_GONE: nor is there one. With the lock
 * held, so that it doesn't end in between. */
Error owned_folder_open_locked(OwnedFolder *owned, bool ending, const char *inside, unsigned how,
                               Resource **resource);

/* Ends it, once, also when two threads ask at the same time. ended: from now on there is none; otherwise the
 * next open begins with an empty one. Without the lock. */
void owned_folder_end(OwnedFolder *owned, bool ended);

#endif
