/* remove: a file, a link itself or an empty folder. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>

#include "../res2h/res2h.h"
#include "errors.h"
#include "names.h"

int remove(const char *path)
{
    Name *name = name_new(path);

    if (!name)
        return -1;

    Error e = res2h_remove(name->path);

    /* In POSIX the mark of a file doesn't keep it from being removed. */
    if (e == ERROR_FILE_READ_ONLY && name_unprotect(name)) {
        e = res2h_remove(name->path);
        if (e != OK)
            name_protect(name);
    }
    free(name);
    if (e == OK)
        return 0;
    errno = error_to_errno(e);
    return -1;
}
