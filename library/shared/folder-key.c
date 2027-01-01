#include "folder-key.h"

#include <string.h>

Error path_join(const char *base, const char *path, char joined[FOLDER_PATH_SIZE])
{
    size_t length = 1;

    if (!*path || (*path != '/' && !base))
        return ERROR_FILE_BAD_NAME;
    if (*path == '/') {
        strcpy(joined, "/");
    } else {
        length = strlen(base);
        memmove(joined, base, length + 1);
    }
    while (*path) {
        size_t name = strcspn(path, "/");

        if (name == 2 && memcmp(path, "..", 2) == 0) {
            while (length > 1 && joined[length - 1] != '/')
                length--;
            if (length > 1)
                length--;
        } else if (name > 0 && !(name == 1 && *path == '.')) {
            size_t slash = length > 1;

            if (length + slash + name >= FOLDER_PATH_SIZE)
                return ERROR_FILE_BAD_NAME;
            if (slash)
                joined[length++] = '/';
            memcpy(joined + length, path, name);
            length += name;
        }
        joined[length] = '\0';
        path += name;
        if (*path == '/')
            path++;
    }
    return OK;
}

Error folder_key(const char *path, char folder[FOLDER_PATH_SIZE], char key[FOLDER_KEY_SIZE])
{
    Error e = path_join(NULL, path, folder);

    if (e != OK)
        return e;

    char *slash = strrchr(folder, '/');
    const char *name = slash + 1;

    if (!*name || strlen(name) >= NAME_SIZE)
        return ERROR_FILE_BAD_NAME;
    for (; *name; name++) {
        *key++ = *name;
        if (*name == '~')
            *key++ = '0';
    }
    *key = '\0';
    slash[slash == folder] = '\0'; /* of "/tmp" the folder is "/" */
    return OK;
}
