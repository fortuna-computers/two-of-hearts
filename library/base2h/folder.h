/* base2h: folders and links. Full description: doc/developer/b2h-folder.md
 *
 * All paths are full ones: b2h_program_full_path makes one from a short path. Moving, copying and removing them is
 * res2h_move, res2h_copy and res2h_remove, as for any path. */
#ifndef BASE2H_FOLDER_H
#define BASE2H_FOLDER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"
#include "program-types.h" /* NAME_SIZE */

/* The library exports what is declared from here on, and nothing else of its own. */
#pragma GCC visibility push(default)

typedef enum { B2H_FILE, B2H_FOLDER, B2H_LINK, B2H_STREAM, B2H_BLOCK, B2H_DATABASE, B2H_GIVEN } B2hFileType;

typedef struct {
    char name[NAME_SIZE];
    B2hFileType type;
    uint64_t size;      /* 0: has none */
    int64_t changed_us; /* since 1970, UTC; 0: not known */
    bool executable, read_only;
} B2hFileInfo;

/* A folder that is being listed. */
typedef struct B2hFolder B2hFolder;

/* Of a link: of itself, not of what it leads to. */
Error b2h_file_info(const char *path, B2hFileInfo *info);

Error b2h_folder_create(const char *path); /* the folder above must exist */
Error b2h_folder_open(const char *path, B2hFolder **folder); /* NULL after an error */

/* ERROR_KEYS_END: no more, also each time after that. */
Error b2h_folder_next(B2hFolder *folder, B2hFileInfo *item);
void b2h_folder_close(B2hFolder *folder);

/* `to` is kept as given: it needs not exist, and without "/" at the start it is from the link's folder. */
Error b2h_link_create(const char *path, const char *to);

/* Where it leads. ERROR_WRONG_TYPE: not a link. ERROR_BAD_REQUEST: it doesn't fit in size. */
Error b2h_link_target(const char *path, char *to, size_t size);

#pragma GCC visibility pop

#endif
