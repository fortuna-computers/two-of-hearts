/* A path as what remove and rename need of it: what they do is done to the folder. */
#ifndef C_NAMES_H
#define C_NAMES_H

#include <stdbool.h>

#include "error.h"
#include "folder-key.h"
#include "program-types.h"

/* None of it is for other libraries. */
#pragma GCC visibility push(hidden)

typedef struct {
    char path[FOLDER_PATH_SIZE]; /* full */
    char folder[FOLDER_PATH_SIZE];
    char key[FOLDER_KEY_SIZE + sizeof "/read_only"]; /* in the folder; the rest is for a field of it */
} Name;

/* A path from the current folder, or a full one. NULL, and errno: to be freed after use. */
Name *name_new(const char *path);

/* As res2h_db_open, only of the folder that has it: anything else is ERROR_FILE_NOT_FOLDER. */
Error name_open_folder(const Name *name, unsigned how, Database **folder);

/* Takes off its mark `read_only`. False: it has none, or the mark can't be taken off. */
bool name_unprotect(Name *name);
void name_protect(Name *name);

#pragma GCC visibility pop

#endif
