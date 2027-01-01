/* rename: whole or not at all, also if something has the new name. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../res2h/res2h.h"
#include "errors.h"
#include "names.h"

/* Which file it is, as its folder tells: a link is itself, and not what it leads to. */
typedef struct {
    int64_t id, device; /* 0: not known */
} Which;

static bool get_number(Database *folder, Name *name, const char *field, int64_t *number)
{
    char *end = name->key + strlen(name->key);

    strcpy(end, field);

    Error e = res2h_db_get_int(folder, name->key, number);

    *end = '\0';
    return e == OK;
}

static Which which_file(Database *folder, Name *name)
{
    Which which = { 0, 0 };

    if (!get_number(folder, name, "/id", &which.id) || !get_number(folder, name, "/device", &which.device))
        which.id = 0;
    return which;
}

static bool is_there(Database *folder, const Name *name)
{
    DbType type;

    return res2h_db_get_type(folder, name->key, &type) == OK;
}

static Error move(Name *from, Name *to)
{
    Database *from_folder, *to_folder;
    Error e = name_open_folder(from, OPEN_WRITE, &from_folder);

    if (e != OK)
        return e;
    e = name_open_folder(to, OPEN_WRITE, &to_folder);
    if (e != OK) {
        res2h_db_close(from_folder);
        return e;
    }

    Which a = which_file(from_folder, from), b = which_file(to_folder, to);
    bool is_same = (a.id && a.id == b.id && a.device == b.device) || strcmp(from->path, to->path) == 0;

    if (!is_there(from_folder, from)) {
        e = ERROR_FILE_NOT_FOUND;
    } else if (!is_same) {
        e = res2h_db_move(from_folder, from->key, to_folder, to->key, true);
        if (e == OK)
            e = res2h_flush(HANDLE(from_folder), NULL);
        if (e != OK)
            res2h_db_undo(from_folder);
    }
    res2h_db_close(to_folder);
    res2h_db_close(from_folder);
    return e;
}

int rename(const char *old, const char *new)
{
    Name *from = name_new(old), *to = from ? name_new(new) : NULL;

    if (!to) {
        free(from);
        return -1;
    }

    Error e = move(from, to);

    /* As remove, of what has the new name. */
    if (e == ERROR_FILE_READ_ONLY && name_unprotect(to)) {
        e = move(from, to);
        if (e != OK)
            name_protect(to);
    }
    free(from);
    free(to);
    if (e == OK)
        return 0;
    errno = e == ERROR_NOT_SUPPORTED ? EXDEV : error_to_errno(e); /* as of two devices */
    return -1;
}
