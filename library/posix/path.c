/* posix.1: paths. */
#include "posix.h"

#include <limits.h>

#include "../base2h/program.h"

/* A name has at most 255 characters, as FAT counts them: one of four bytes is two. The kernel only says that the path
 * isn't valid. */
static bool has_long_name(const char *path)
{
    int length = 0;

    for (; *path && length <= NAME_MAX; path++) {
        const unsigned char c = (unsigned char)*path;

        length = c == '/' ? 0 : length + ((c & 0xC0) != 0x80) + (c >= 0xF0);
    }
    return length > NAME_MAX;
}

int full_path(const char *path, char full[FOLDER_PATH_SIZE])
{
    if (!*path)
        return failed(ENOENT);
    if (has_long_name(path))
        return failed(ENAMETOOLONG);

    Error e = b2h_program_full_path(path, full, FOLDER_PATH_SIZE);

    return e == ERROR_FILE_BAD_NAME ? failed(ENAMETOOLONG) : result_of(e);
}
