/* For modules whose resources are folders of files: the details of what is in a folder as the values
 * of a database, such as "song.mp3/size", and the changes of `update` as what they do to files.
 * Full description: doc/internals/folder.md */
#ifndef FOLDER_H
#define FOLDER_H

#include "resolver/resource.h"

#define NAME_SIZE 766     /* 255 characters in UTF-8, and the final zero */
#define TARGET_SIZE 1024  /* of a link */

/* Divides a key into the name and what comes after it: "song.mp3" and "size", or "". name has
 * NAME_SIZE bytes. ERROR_FILE_BAD_NAME, or ERROR_NOT_FOUND if there is a third part. */
Error folder_split(const char *key, char *name, const char **field);

/* The answer to `get`. target: of a link, or NULL. */
Error folder_get(const Details *details, const char *target, const char *field, DbValue *value);

/* The answer to `list` of one name: which fields it has. */
Error folder_list_fields(const Details *details, Names *names);

typedef enum { FOLDER_END, FOLDER_CREATE, FOLDER_EDIT, FOLDER_REMOVE, FOLDER_MOVE } FolderAction;

/* What some changes of the same name do together. Large: not for the stack. */
typedef struct {
    FolderAction action;
    char name[NAME_SIZE];
    ResourceType type;  /* CREATE: RESOURCE_FOLDER or RESOURCE_LINK */
    const char *target; /* CREATE of a link; never empty */
    bool set_date, set_executable, set_read_only; /* EDIT, and CREATE too */
    int64_t date;
    bool executable, read_only;
    Resource *to; /* MOVE, as in DbChange */
    char new_name[NAME_SIZE];
    bool replace;
} FolderChange;

/* Reads the next one, and moves *changes after it; FOLDER_END after the last. An error if what it
 * asks makes no sense for a file. */
Error folder_next_change(const DbChange **changes, FolderChange *change);

/* Do the changes from `first` until `end` say anything about this name? Then what is on the disk
 * now doesn't tell whether a later one is right. */
bool folder_changes_name(const DbChange *first, const DbChange *end, const char *name);

/* "2026-12-28T12:34:56.789012Z", in UTC, and back. */
#define DATE_SIZE 28
void folder_date_to_text(int64_t date, char text[DATE_SIZE]);
bool folder_date_from_text(const char *text, int64_t *date);

#endif
