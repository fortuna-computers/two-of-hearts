/* For modules whose resources are folders of files: the details of what is in a folder as the values
 * of a database, such as "song.mp3/size", and the changes of `update` as what they do to files.
 * Full description: doc/internals/folder.md */
#ifndef FOLDER_H
#define FOLDER_H

#include "memory-stream.h"
#include "pty.h"
#include "resolver/resource.h"

#define TARGET_SIZE 1024 /* of a link */

/* As in the field `type`: "file". */
const char *folder_type_name(ResourceType type);

/* `id` or `device`, which say which file it is. Nobody can set them. */
bool folder_is_identity(const char *field);

/* Divides a key into the name and what comes after it: "song.mp3" and "size", or "". name has
 * NAME_SIZE bytes. ERROR_FILE_BAD_NAME, or ERROR_NOT_FOUND if there is a third part. */
Error folder_split(const char *key, char *name, const char **field);

/* The answer to `get`. target: of a link, or NULL. The options of a stream are for its module to tell. */
Error folder_get(const Details *details, const char *target, const char *field, DbValue *value);

/* The answer to `list` of one name: which fields it has, and the details, which save who asked another search. */
Error folder_list_fields(const Details *details, Names *names);

typedef enum { FOLDER_END, FOLDER_CREATE, FOLDER_EDIT, FOLDER_REMOVE, FOLDER_MOVE } FolderAction;

/* What some changes of the same name do together. Large: not for the stack. */
typedef struct {
    FolderAction action;
    char name[NAME_SIZE];
    ResourceType type;  /* CREATE: any but RESOURCE_FILE and RESOURCE_GIVEN. See folder_creates_in_memory */
    const char *target; /* CREATE of a link; never empty */
    MemoryStreamOptions stream; /* CREATE of a stream. Not checked together */
    uint64_t size;              /* CREATE of a block */
    bool pty;                   /* CREATE of a pty: type is RESOURCE_FOLDER */
    int columns, rows;          /* CREATE of a pty. Checked */
    bool set_date, set_executable, set_read_only; /* EDIT, and CREATE too */
    int64_t date;
    bool executable, read_only;
    Resource *to; /* MOVE, as in DbChange */
    char new_name[NAME_SIZE];
    bool replace;
} FolderChange;

/* Reads the next one, and moves *changes after it; FOLDER_END after the last. An error if what it
 * asks makes no sense in a folder. */
Error folder_next_change(const DbChange **changes, FolderChange *change);

/* Can this be in a folder of files? The others are only created in memory, by `ipc`. */
static inline bool folder_is_of_files(ResourceType type)
{
    return type == RESOURCE_FILE || type == RESOURCE_FOLDER || type == RESOURCE_LINK;
}

/* Does it create what only `ipc` can? */
static inline bool folder_creates_in_memory(const FolderChange *change)
{
    return change->action == FOLDER_CREATE && (change->pty || !folder_is_of_files(change->type));
}

/* Do the changes from `first` until `end` say anything about this name? Then what is on the disk
 * now doesn't tell whether a later one is right. */
bool folder_changes_name(const DbChange *first, const DbChange *end, const char *name);

/* "2026-12-28T12:34:56.789012Z", in UTC, and back. */
#define DATE_SIZE 28
void folder_date_to_text(int64_t date, char text[DATE_SIZE]);
bool folder_date_from_text(const char *text, int64_t *date);

#endif
