/* Creating connections, servers and UDP. They aren't opened by their short path, such as /net/tcp/server/80,
 * since then the program wouldn't know where their `settings` are. */
#include "network-entry.h"

#define _DEFAULT_SOURCE /* stpcpy isn't in standard C */
#include <string.h>

#include "gate.h"

#define MESSAGE_SIZE 128 /* "10.0.0.5:53124 /net/tcp/connections/7" */

char *write_number(char *to, unsigned number)
{
    char digits[10];
    int count = 0;

    do
        digits[count++] = (char)('0' + number % 10);
    while ((number /= 10) > 0);
    while (count > 0)
        *to++ = digits[--count];
    *to = '\0';
    return to;
}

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

static Error set_text(Database *db, const char *name, const char *key, const char *text)
{
    char full_key[NETWORK_PATH_SIZE];

    network_entry_path(name, key, full_key);
    return text ? res2h_db_set_text(db, full_key, text) : OK;
}

static Error set_port(Database *db, const char *name, uint16_t port)
{
    char full_key[NETWORK_PATH_SIZE];

    network_entry_path(name, "port", full_key);
    return res2h_db_set_int(db, full_key, port);
}

static Error save(const char *all, const char *name, const NetworkEntry *wanted)
{
    Database *db;
    Error e = res2h_db_open(all, OPEN_WRITE, &db, NULL, 0);

    if (e != OK)
        return e;
    e = res2h_db_set_empty(db, name, DB_OBJECT);
    if (e == OK)
        e = set_text(db, name, "to", wanted->to);
    if (e == OK)
        e = set_text(db, name, "from", wanted->from);
    if (e == OK && !wanted->to && !wanted->from)
        e = set_port(db, name, wanted->port);
    if (e != OK)
        res2h_db_undo(db);

    Error closed = res2h_db_close(db);

    return e != OK ? e : closed;
}

Error network_entry_create(const char *all, const NetworkEntry *wanted, unsigned how, char folder[NETWORK_PATH_SIZE],
                           Stream **data)
{
    char path[NETWORK_PATH_SIZE];
    char *name = stpcpy(stpcpy(folder, all), "/");
    Error e;

    *data = NULL;
    do { /* taken by another library of this program, or by a program that had the same number */
        make_name(name);
        e = save(all, name, wanted);
    } while (e == ERROR_FILE_EXISTS);
    if (e != OK)
        return e;
    network_entry_path(folder, "data", path);
    e = res2h_stream_open(path, how, data, 0);
    if (e != OK)
        res2h_remove(folder);
    return e;
}

bool network_entry_folder(const char *all, const char *path, char folder[NETWORK_PATH_SIZE])
{
    static const char data[] = "/data";
    const size_t length = strlen(path), start = strlen(all) + 1; /* of its name */

    if (length < start + sizeof data || strncmp(path, all, start - 1) != 0 || path[start - 1] != '/' ||
        strcmp(path + length - (sizeof data - 1), data) != 0)
        return false;

    size_t folder_length = length - (sizeof data - 1);

    /* Its `settings` must fit too. */
    if (folder_length + sizeof "/settings" > NETWORK_PATH_SIZE || memchr(path + start, '/', folder_length - start))
        return false;
    memcpy(folder, path, folder_length);
    folder[folder_length] = '\0';
    return true;
}

Error network_entry_visitor(Stream *server, char folder[NETWORK_PATH_SIZE], char address[NETWORK_ADDRESS_SIZE],
                            uint32_t limit_ms)
{
    char message[MESSAGE_SIZE];
    size_t got;
    Error e = res2h_stream_read(server, message, sizeof message - 1, &got, limit_ms);

    if (e != OK)
        return e;
    message[got] = '\0';

    char *space = strchr(message, ' ');

    if (!space || space - message >= NETWORK_ADDRESS_SIZE || strlen(space + 1) + sizeof "/settings" > NETWORK_PATH_SIZE)
        return ERROR_OTHER_VERSION; /* of the kernel, which writes another message */
    *space = '\0';
    strcpy(folder, space + 1);
    if (address)
        strcpy(address, message);
    return OK;
}
