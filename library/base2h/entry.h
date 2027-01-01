/* base2h: a thing as it is in its folder, for folder.c and link.c. */
#ifndef BASE2H_ENTRY_H
#define BASE2H_ENTRY_H

#include "../res2h/res2h.h"
#include "folder-key.h"

/* The folder of a path, open, and the key of the last name there. */
typedef struct {
    Database *folder;
    char path[FOLDER_PATH_SIZE];                         /* of the folder */
    char key[FOLDER_KEY_SIZE + sizeof "/executable"];    /* the name, and after it a field */
    size_t name;                                         /* how much of key is the name */
} Entry;

/* As res2h_db_open, of a folder only: ERROR_FILE_NOT_FOLDER. */
Error open_as_folder(const char *path, unsigned how, Database **folder);

/* After OK, entry_close must follow. ERROR_FILE_BAD_NAME: also "/", which is in no folder. */
Error entry_open(const char *path, unsigned how, Entry **entry);

/* The key of a field such as "/type", until the next. */
const char *entry_key(Entry *entry, const char *field);

/* Saves and closes, or, after the error `e`, forgets the changes. Returns the first error. */
Error entry_close(Entry *entry, Error e);

/* The type of what is there. ERROR_FILE_NOT_FOUND: nothing. */
Error entry_type(Entry *entry, char *type, size_t size);

#endif
