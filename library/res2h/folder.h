/* res2h: what has no call of the kernel, and is done to the folder of the path. */
#ifndef RES2H_FOLDER_H
#define RES2H_FOLDER_H

#include "res2h.h"

/* As res2h_db_open, of a folder only: a file, which the kernel would read as a database, and any other thing is
 * ERROR_FILE_NOT_FOLDER. */
Error open_folder(const char *path, unsigned how, Database **folder);

/* Saves and closes, or, after the error `e`, forgets the changes. Returns the first error. */
Error close_folder(Database *folder, Error e);

#endif
