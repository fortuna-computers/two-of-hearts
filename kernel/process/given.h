/* Giving something open to a program that already runs, in a `shared` folder (ipc.h). Only for this folder.
 * Full description: doc/internals/ipc.md, "Giving something open" */
#ifndef GIVEN_H
#define GIVEN_H

#include "handles.h"

/* For a program's open that was ERROR_WRONG_TYPE: if what is at the path was given, takes it, and it becomes a
 * handle of this program. how: as in that open. ERROR_WRONG_TYPE: it wasn't given, or is of another type.
 * ERROR_FILE_READ_ONLY: to write, and the giver couldn't. ERROR_NOT_SUPPORTED: OPEN_EMPTY or OPEN_END. After an
 * error it is still there. */
Error given_open(Process *process, const char *path, unsigned how, HandleType type, long *handle);

#endif
