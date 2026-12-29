/* A file as a database: its values in memory, shared by all who have it open, and saved whole. Only for
 * database.c, db-move.c, bytes.c and draft.c; for the rest it is a resource as that of any module.
 * Full description: doc/internals/database.md "Files" */
#ifndef DB_FILE_H
#define DB_FILE_H

#include "resolver.h"

/* The one of an OpenResource that is a file, while somebody has it open as a database. */
typedef struct FileDatabase FileDatabase;

/* One more user of what is open: of a file, its FileDatabase is made if there is none. The text isn't
 * read yet. Of anything else, join, hold and leave do nothing. ERROR_FILE_BEING_WRITTEN: somebody writes to
 * the file as text. ERROR_FILE_OPEN: it is mapped. */
Error file_database_join(OpenResource *open);

/* The same for who is a user already, or has places_updating. It can't fail. */
void file_database_hold(OpenResource *open);

/* Before resolver_close. The last one frees the values. */
void file_database_leave(OpenResource *open);

/* resolver_begin, for its users: of a file, *resource is the database. resolver_end ends it. */
Error file_database_begin(OpenResource *open, Resource **resource);

/* Reads the text, unless that was done. Until then each call that needs the values does it. bad_line: from
 * 1, for ERROR_BAD_TEXT; otherwise 0. */
Error file_database_read(OpenResource *open, int *bad_line);

/* Can a file with the name that it has now keep this value or comment? Of a resource from
 * file_database_begin. */
Error file_database_check(Resource *resource, const DbChange *change);

/* ---- The file as text, for the users of its FileDatabase. With places_updating ---- */

/* All of the file at one moment. */
typedef struct {
    char *bytes; /* to be freed; never NULL */
    size_t size;
    bool is_json;
    unsigned version; /* what the save of a FileDatabase gave it; 0: never as this was in the file */
} FileText;

Error file_database_read_text(OpenResource *open, FileText *text);

/* Saves a text that was edited from `original`, and fills in the rest of *text, which has its bytes and
 * size. If nobody else saved meanwhile, the file becomes exactly this text; else only what was edited
 * is changed. Tells who subscribed. bad_line is set for ERROR_BAD_TEXT only. */
Error file_database_save_text(OpenResource *open, const FileText *original, FileText *text, int *bad_line);

#endif
