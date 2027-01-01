/* res2h: creating streams, blocks and databases, which is done in their folder: doc/internals/ipc.md "Creating". */
#include "res2h.h"

#include <stdlib.h>
#include <string.h>

#include "folder-key.h"
#include "folder.h"

/* A thing that is being created, in one change of its folder. */
typedef struct {
    Database *folder;
    char path[FOLDER_PATH_SIZE];
    char key[FOLDER_KEY_SIZE + sizeof "/message"]; /* the name, and after it a field */
    size_t name;                                   /* how much of key is the name */
} New;

/* Opens the folder and puts in it the empty thing and its type. After OK, end() must follow. */
static Error begin(const char *path, const char *type, New **new)
{
    New *n = malloc(sizeof *n);

    if (!n)
        return ERROR_NO_MEMORY;

    Error e = folder_key(path, n->path, n->key);

    if (e == OK)
        e = open_folder(n->path, OPEN_WRITE, &n->folder);
    if (e != OK) {
        free(n);
        return e;
    }
    n->name = strlen(n->key);
    e = res2h_db_set_empty(n->folder, n->key, DB_OBJECT);
    if (e == OK) {
        strcpy(n->key + n->name, "/type");
        e = res2h_db_set_text(n->folder, n->key, type);
    }
    if (e != OK) {
        e = close_folder(n->folder, e);
        free(n);
        return e;
    }
    *new = n;
    return OK;
}

/* The key of a field of the new thing, until the next. */
static const char *field(New *n, const char *name)
{
    strcpy(n->key + n->name, name);
    return n->key;
}

/* Creates it, or, after the error `e`, nothing. */
static Error end(New *n, Error e)
{
    e = close_folder(n->folder, e);
    free(n);
    return e;
}

Error res2h_create_stream(const char *path, const StreamOptions *options)
{
    const StreamOptions none = { 0 };
    New *n;
    Error e = begin(path, "stream", &n);

    if (e != OK)
        return e;
    if (!options)
        options = &none;
    e = res2h_db_set_text(n->folder, field(n, "/readers"), options->to_everyone ? "everyone" : "one");
    if (e == OK)
        e = res2h_db_set_bool(n->folder, field(n, "/pipe"), options->pipe);
    if (e == OK)
        e = res2h_db_set_bool(n->folder, field(n, "/keep"), options->keep);
    if (e == OK)
        e = res2h_db_set_int(n->folder, field(n, "/message"), (int64_t)options->message);
    if (e == OK && options->queue)
        e = res2h_db_set_int(n->folder, field(n, "/queue"), (int64_t)options->queue);
    return end(n, e);
}

Error res2h_create_block(const char *path, uint64_t size)
{
    New *n;
    Error e = begin(path, "block", &n);

    if (e != OK)
        return e;
    return end(n, res2h_db_set_int(n->folder, field(n, "/size"), (int64_t)size));
}

Error res2h_create_database(const char *path)
{
    New *n;
    Error e = begin(path, "database", &n);

    return e == OK ? end(n, OK) : e;
}
