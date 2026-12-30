/* The user's layer of a database of settings: its file in /sd/settings. Only a real file in a real folder counts,
 * since a link could lead back to /settings.
 * Full description: doc/internals/settings.md */
#ifndef USER_FILE_H
#define USER_FILE_H

#include "resolver/db-node.h"
#include "resolver/resource.h"

#define USER_FOLDER "/sd/settings"
#define DEFAULTS_FOLDER "/rom/settings"

/* The database whose file is encrypted, and what a file is called that couldn't be decrypted, after the first save. */
#define SECRETS "secrets"
#define OLD_SECRETS "secrets.old"

/* Of a database, with its zero. In all of these, `name` was checked: it has nothing that is special in a key. */
#define SETTINGS_NAME_SIZE 256

/* Which contents the file has, only to compare. All zeros: there is no file, or no card. */
typedef struct {
    bool there;
    uint64_t device; /* the card, and each time that it is mounted */
    int64_t size;
    int64_t date;
} UserFileState;

/* Without reading the file. No file and no card are OK. */
Error user_file_look(const char *name, UserFileState *state);

/* False also if it can't be known: until the clock is set, all that is saved gets the same date. */
bool user_file_is_same(const UserFileState *a, const UserFileState *b);

/* Its values, to be freed; an empty object if there is no file. ERROR_BAD_TEXT: it isn't valid, and the log says
 * where, or why it can't be decrypted. After an error *root is NULL. *state, from user_file_look, is changed if the
 * file must be read again also when it is the same: the NVRAM, which has the key, failed. */
Error user_file_read(const char *name, UserFileState *state, Node **root);

/* The file while it is changed. */
typedef struct UserFile UserFile;

/* Also its values as they are now; an empty object if there is no file, which is only created by a save.
 * ERROR_SETTINGS_NO_CARD. ERROR_WRONG_TYPE: a link or folder has its name. ERROR_BAD_TEXT: it isn't valid. If the
 * secrets can't be decrypted they are an empty object, and a save puts the file aside; the error is that of the NVRAM
 * only if it failed.
 * After an error both are NULL. */
Error user_file_open(const char *name, UserFile **file, Node **root);

/* Makes these changes in the file, or none. */
Error user_file_save(UserFile *file, const DbChange *changes);

/* Its values as they are now. */
Error user_file_values(UserFile *file, Node **root);

void user_file_close(UserFile *file);

/* ---- The folders ---- */

/* The files, without links and folders. No folder is OK. */
Error settings_list_defaults(Names *names);
Error user_files_list(Names *names);

/* Removes all those that are in this object, or none if one can't be. */
Error user_files_remove(const Node *files);

/* Its line in the log, if e is ERROR_BAD_TEXT. line: 0 if it isn't known. */
void settings_log_bad(const char *path, int line);

#endif
