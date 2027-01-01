/* base2h: links. */
#include "folder.h"

#include <string.h>

#include "entry.h"

Error b2h_link_create(const char *path, const char *to)
{
    Entry *entry;

    if (!to)
        return ERROR_BAD_REQUEST;

    Error e = entry_open(path, OPEN_WRITE, &entry);

    if (e != OK)
        return e;
    e = res2h_db_set_empty(entry->folder, entry_key(entry, ""), DB_OBJECT);
    if (e == OK)
        e = res2h_db_set_text(entry->folder, entry_key(entry, "/type"), "link");
    if (e == OK)
        e = res2h_db_set_text(entry->folder, entry_key(entry, "/to"), to);
    return entry_close(entry, e);
}

Error b2h_link_target(const char *path, char *to, size_t size)
{
    char type[16];
    Entry *entry;
    Error e = entry_open(path, OPEN_READ, &entry);

    if (e == ERROR_FILE_BAD_NAME && strcmp(path, "/") == 0)
        return ERROR_WRONG_TYPE; /* a folder, which is in no folder */
    if (e != OK)
        return e;
    e = entry_type(entry, type, sizeof type);
    if (e == OK && strcmp(type, "link") != 0)
        e = ERROR_WRONG_TYPE;
    if (e == OK)
        e = res2h_db_get_text(entry->folder, entry_key(entry, "/to"), to, size, NULL);
    return entry_close(entry, e);
}
