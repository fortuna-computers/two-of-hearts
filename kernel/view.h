/* What modules say of what they have, so that it is found by path and later opened.
 * Full description: doc/internals/view.md */
#ifndef VIEW_H
#define VIEW_H

#include "error.h"
#include "volume.h"

typedef enum { ROW_DATABASE, ROW_STREAM, ROW_BLOCK, ROW_LINK, ROW_VOLUME } RowType;

typedef struct Row Row;

/* What is at a path. About 1 KB. */
typedef struct {
    const Row *what;
    int item;          /* which one, if it is inside a changing folder: 12 for /proc/12/info */
    char inside[1024]; /* ROW_VOLUME: the path inside it. ROW_LINK, only from find: where it leads */
} Found;

/* One row of a module's table. It never changes, and stays for ever. */
struct Row {
    const char *name; /* NULL in resolver_add, and in what find gives */
    RowType type;
    /* ROW_DATABASE, both optional; the rows come first: */
    const Row *keys; /* ends with a row of zeros. None is a ROW_LINK */
    /* item is the folder's own. Fills in what, and item or inside if needed. Called without any
     * lock, maybe by several threads at once. ERROR_FILE_NOT_FOUND if it has no such name; any
     * other error becomes the answer of resolver_find too. */
    Error (*find)(int item, const char *name, Found *found);
    Volume *volume; /* ROW_VOLUME */
};

/* Registers /tmp, /rom, and the cards as they are mounted. After resolver_init, ramdisk_init and
 * rom_init, before fs_start. */
void view_init(void);

#endif
