/* A path as the folder that has it and the key of its last name there, for the code of a library: what a program does
 * to a thing by its path, it often does to the folder: doc/internals/folder.md. */
#ifndef SHARED_FOLDER_KEY_H
#define SHARED_FOLDER_KEY_H

#include "error.h"
#include "program-types.h"

#define FOLDER_PATH_SIZE 1024            /* the kernel's limit of a path, with the zero */
#define FOLDER_KEY_SIZE (2 * NAME_SIZE)  /* a name in which each ~ became two characters */

/* The path as the kernel reads it: `//`, `.` and a `/` at the end go, and `..` takes the name before it. A path that
 * doesn't begin with `/` starts from `base`, which is such a clean path, or NULL if there is none.
 * ERROR_FILE_BAD_NAME: empty, too long, or without `/` at the start and without a base. */
Error path_join(const char *base, const char *path, char joined[FOLDER_PATH_SIZE]);

/* "/tmp/a~b" is the folder "/tmp" and the key "a~0b". ERROR_FILE_BAD_NAME: also "/", which is in no folder. */
Error folder_key(const char *path, char folder[FOLDER_PATH_SIZE], char key[FOLDER_KEY_SIZE]);

#endif
