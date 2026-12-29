/* Only for the files of this folder: a copy or move while it runs, and what one file or folder needs alike. */
#ifndef COPYING_H
#define COPYING_H

#include "block.h"
#include "copy.h"
#include "database.h"
#include "resolver/folder.h"

#define LONGEST_PATH 1023 /* bytes, as in the resolver */

/* One of the two paths, divided. */
typedef struct {
    char *folder_path;
    char *name;
    char *key; /* the name as a key of the folder */
    Database *folder;
} Side;

/* Something inside a folder that was copied, and that a move must remove. */
typedef struct Copied Copied;

typedef struct {
    Side from, to;         /* a copy doesn't use `from` */
    const char *from_path; /* as it was given */
    bool moves, replace;
    CopyProgress *progress;
    char *buffer; /* COPY_BUFFER_SIZE bytes, or NULL until it is needed */

    /* The original: */
    ResourceType type;    /* a file, folder or link */
    Block *source;        /* of a file, or NULL */
    Database *original;   /* of a folder that is copied, or NULL */
    char *target;         /* of a link, or NULL */
    bool executable, read_only;
    char date[DATE_SIZE]; /* "": the copy gets the current one */

    /* The copy, until it has its final name: */
    char *temporary_path; /* NULL: there is none */
    char *temporary_key;
    Copied *first, *last; /* of a folder that moves: each folder before what is in it */
} Copy;

/* ---- copy.c ---- */

/* One text after the other. To be freed; NULL without memory. */
char *join(const char *before, const char *between, const char *after);

/* Not a file, which would be read as a database: ERROR_FILE_NOT_FOLDER. */
Error open_folder(const char *path, unsigned how, Database **folder);

bool is_cancelled(const Copy *c);

/* One of the values of a name in its folder. They need a flush. */
Error set_text(Database *folder, const char *name_key, const char *field, const char *text);
Error set_mark(Database *folder, const char *name_key, const char *field, bool mark);

/* A new link, or a folder if target is NULL. */
Error create_name(Database *folder, const char *name_key, const char *target);

/* Also with the mark read_only, which comes back if it can't be removed. */
Error remove_name(Database *folder, const char *name_key, bool read_only);

/* All the contents, flushed, with the progress. */
Error copy_bytes(Copy *c, Block *source, Block *copy);

/* ---- folders.c: what is inside a folder ---- */

/* The size of all of it. Looks for what can't be copied, and for the folder of `to`, ERROR_BAD_REQUEST. */
Error folder_count(const Copy *c, int64_t *total);

/* Into the folder with the temporary name. */
Error folder_copy(Copy *c);

/* What folder_copy copied, and nothing else. An error with one doesn't stop the others; the first is returned. */
Error folder_remove_originals(const Copy *c);

/* All that is in the folder with the temporary name. The same of errors. */
Error folder_remove_copies(const Copy *c);

/* Of folder_copy. */
void folder_forget(Copy *c);

#endif
