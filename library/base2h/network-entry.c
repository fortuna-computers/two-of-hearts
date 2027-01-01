/* base2h: creating connections, servers and UDP. They aren't opened by their short path, such as /net/tcp/server/80,
 * since then the program wouldn't know where their `settings` are. */
#include "network-entry.h"

#define _DEFAULT_SOURCE /* stpcpy isn't in standard C */
#include <string.h>

#include "address.h"
#include "gate.h"

void network_entry_path(const char *folder, const char *inside, char path[NETWORK_PATH_SIZE])
{
    strcpy(stpcpy(stpcpy(path, folder), "/"), inside);
}

/* "p7-3": another one each time. */
static void make_name(char *name)
{
    static unsigned count;

    *name++ = 'p';
    name = write_number(name, (unsigned)process_own()->number);
    *name++ = '-';
    write_number(name, __atomic_add_fetch(&count, 1, __ATOMIC_RELAXED));
}

static Error save(const char *all, const char *name, const char *key, const DbValue *value)
{
    char full_key[NETWORK_PATH_SIZE];
    Database *db;
    Error e = res2h_db_open(all, OPEN_WRITE, &db, NULL, 0);

    if (e != OK)
        return e;
    network_entry_path(name, key, full_key);
    e = res2h_db_set_empty(db, name, DB_OBJECT);
    if (e == OK)
        e = value->type == DB_TEXT ? res2h_db_set_text(db, full_key, value->text)
                                   : res2h_db_set_int(db, full_key, value->integer);
    if (e != OK)
        res2h_db_undo(db);

    Error closed = res2h_db_close(db);

    return e != OK ? e : closed;
}

Error network_entry_create(const char *all, const char *key, const DbValue *value, unsigned how,
                           char folder[NETWORK_PATH_SIZE], Stream **data)
{
    char path[NETWORK_PATH_SIZE];
    char *name = stpcpy(stpcpy(folder, all), "/");
    Error e;

    *data = NULL;
    do { /* a program that took this one's place may still have some, by the same number */
        make_name(name);
        e = save(all, name, key, value);
    } while (e == ERROR_FILE_EXISTS);
    if (e != OK)
        return e;
    network_entry_path(folder, "data", path);
    e = res2h_stream_open(path, how, data, 0);
    if (e != OK)
        res2h_remove(folder);
    return e;
}
