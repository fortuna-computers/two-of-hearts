/* For modules that keep folders in memory: what has a name in one, and finding it by a path. It has no
 * lock and takes no memory but for new names.
 * Full description: doc/internals/folder.md */
#ifndef NAMED_H
#define NAMED_H

#include "resolver/resource.h"

/* The first member of the module's own struct. */
typedef struct Named Named;
struct Named {
    Resource resource; /* first: who gets one gets its Named. Its type says what this is */
    Named *folder;     /* NULL: a main folder, or without a name any more */
    Named *next, *previous; /* in its folder, in the order of id */
    Named *first, *last;    /* what is in it, of a folder */
    char *name;
    uint64_t id; /* never used twice in a module */
};

/* Where a path leads. */
typedef struct {
    Named *folder; /* where it is or would be; NULL for the main folder itself */
    const char *name; /* of `length` bytes: the path goes on after it */
    size_t length;
    Named *there; /* NULL: nothing */
} NamedPlace;

/* May something have this name? Up to 255 characters (UTF-16 units) of valid UTF-8, not "." nor "..". */
bool named_is_name(const char *name, size_t length);

/* OK also if there is nothing there, but its folder must exist. ERROR_FILE_BAD_NAME,
 * ERROR_FILE_NOT_FOUND, ERROR_FILE_NOT_FOLDER; ERROR_FILE_IS_LINK: a link before the last name. */
Error named_find(Named *main_folder, const char *path, NamedPlace *place);

/* What has this name in a folder, or would. */
NamedPlace named_in(Named *folder, const char *name);

/* The first one in the folder with a larger id, or NULL. A list that goes on this way gives no name
 * twice, whatever is added or removed meanwhile. */
Named *named_after(const Named *folder, uint64_t id);

/* As the last one of the folder, so its id must be the largest. */
void named_put(Named *named, Named *folder);
void named_take(Named *named);

/* May it go there? ERROR_BAD_REQUEST: a folder inside itself. ERROR_FILE_NOT_FOLDER and
 * ERROR_FILE_IS_FOLDER: only a folder takes the place of a folder. Whether what is there may be replaced
 * is for the module to say. */
Error named_check_move(const Named *named, const NamedPlace *to);

/* Gives it that name, and in another folder the next id. What was there keeps its name, for the module to
 * remove. False without memory: nothing changed. */
bool named_move(Named *named, const NamedPlace *to, uint64_t *last_id);

/* A text with a final zero, to be freed. NULL without memory. */
char *named_copy_text(const char *text, size_t length);

#endif
