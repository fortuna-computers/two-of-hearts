/* The tables of iconv, each mapped from its file when a program first needs it, until the program ends. */
#include "iconv-tables.h"

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#include "../res2h/res2h.h"
#include "features.h"
#include "lock.h"

#define PATH_MAX_SIZE 40 /* of the folder and the longest name */

static const struct {
    char name[10];
    unsigned count;
} tables[TABLE_COUNT] = ICONV_TABLES;

static const unsigned short *loaded[TABLE_COUNT];
static volatile int lock[1];

/* A file of another size is as if it weren't there. */
static Error load(const char *folder, IconvTable which)
{
    char path[PATH_MAX_SIZE];
    Block *file;
    void *memory;
    uint64_t size;

    strcpy(path, folder);
    strcat(path, tables[which].name);

    Error e = res2h_block_open(path, OPEN_READ, &file);

    if (e != OK)
        return e;
    e = res2h_block_size(file, &size);
    if (e == OK && size != tables[which].count * sizeof *loaded[which])
        e = ERROR_FILE_DAMAGED;
    if (e == OK)
        e = res2h_block_map(file, &memory);
    if (e == OK)
        loaded[which] = memory;
    else
        res2h_block_close(file);
    return e;
}

const unsigned short *iconv_table(IconvTable which)
{
    Error e = OK;

    LOCK(lock);
    if (!loaded[which])
        e = load("/rom/lib/iconv/", which);
    if (e != OK && e != ERROR_NO_MEMORY)
        e = load("/sd/lib/iconv/", which);

    const unsigned short *table = loaded[which];

    UNLOCK(lock);
    if (!table)
        errno = e == ERROR_NO_MEMORY ? ENOMEM : EINVAL;
    return table;
}
