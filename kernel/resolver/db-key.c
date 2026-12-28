#include "resolver/db-key.h"

#include <string.h>

#include "platform.h"

Error db_key_next(const char **key, char *name, size_t size)
{
    const char *from = *key;
    size_t length = strcspn(from, "/"), written = 0;

    *key = from[length] ? from + length + 1 : NULL;
    if (length == 0 || size == 0)
        return ERROR_BAD_REQUEST;
    if (length == 2 && memcmp(from, "~2", 2) == 0)
        length = 0;
    for (size_t at = 0; at < length; at++) {
        char c = from[at];

        if (c == '~') { /* the last one is followed by "/" or zero, which are refused */
            c = from[++at];
            if (c != '0' && c != '1')
                return ERROR_BAD_REQUEST;
            c = c == '0' ? '~' : '/';
        }
        if (written == size - 1)
            return ERROR_BAD_REQUEST;
        name[written++] = c;
    }
    name[written] = '\0';
    return OK;
}

size_t db_key_write(const char *name, char *key, size_t size)
{
    size_t needed = 0;

    if (!*name) {
        if (size >= 3)
            memcpy(key, "~2", 3);
        return 3;
    }
    for (; *name; name++) {
        if (*name == '~' || *name == '/') {
            if (needed < size)
                key[needed] = '~';
            needed++;
        }
        if (needed < size)
            key[needed] = *name == '~' ? '0' : *name == '/' ? '1' : *name;
        needed++;
    }
    if (needed < size)
        key[needed] = '\0';
    return needed + 1;
}

char *db_key_inside(const char *parent, const char *name)
{
    size_t length = strlen(parent), size = 2 * strlen(name) + 3;
    char *key = mem_alloc(length + 1 + size);

    if (!key)
        return NULL;
    memcpy(key, parent, length);
    if (length > 0)
        key[length++] = '/';
    db_key_write(name, key + length, size);
    return key;
}
