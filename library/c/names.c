#include "names.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "../base2h/program.h"
#include "../res2h/res2h.h"
#include "calls.h"
#include "errors.h"

Name *name_new(const char *path)
{
    Name *name = malloc(sizeof *name);

    if (!name)
        return NULL;

    Error e = *path ? b2h_program_full_path(path, name->path, sizeof name->path) : ERROR_FILE_NOT_FOUND;

    if (e == OK)
        e = folder_key(name->path, name->folder, name->key);
    if (e == OK)
        return name;
    free(name);
    errno = error_to_errno(e);
    return NULL;
}

Error name_open_folder(const Name *name, unsigned how, Database **folder)
{
    ResourceInfo info = { 0 };
    Error e = res2h_db_open(name->folder, how, folder, NULL, 0);

    switch (e) {
    case ERROR_BAD_TEXT: /* a file, which was read as a database */
    case ERROR_WRONG_TYPE:
    case ERROR_FILE_TOO_BIG:
    case ERROR_FILE_OPEN:
    case ERROR_FILE_BEING_WRITTEN: return ERROR_FILE_NOT_FOLDER;
    case OK: break;
    default: return e;
    }
    e = kernel_res_info(*folder, &info);
    if (e == OK && info.type != RESOURCE_FOLDER)
        e = ERROR_FILE_NOT_FOLDER;
    if (e != OK)
        res2h_db_close(*folder);
    return e;
}

/* Sets the mark, if it isn't so yet. False: it was, or it can't be changed. */
static bool change_mark(Name *name, bool mark)
{
    char *field = name->key + strlen(name->key);
    Database *folder;
    bool now = mark;

    if (name_open_folder(name, OPEN_WRITE, &folder) != OK)
        return false;
    strcpy(field, "/read_only");

    bool changes = res2h_db_get_bool(folder, name->key, &now) == OK && now != mark &&
                   res2h_db_set_bool(folder, name->key, mark) == OK;

    *field = '\0';
    return res2h_db_close(folder) == OK && changes;
}

bool name_unprotect(Name *name)
{
    return change_mark(name, false);
}

void name_protect(Name *name)
{
    change_mark(name, true);
}
