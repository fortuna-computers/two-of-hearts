/* What a module gives the resolver: resources, each with its own functions.
 * Full description: doc/internals/resolver.md */
#ifndef RESOURCE_H
#define RESOURCE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"

typedef enum {
    RESOURCE_DATABASE,
    RESOURCE_FOLDER, /* a database of what is in it */
    RESOURCE_STREAM,
    RESOURCE_BLOCK,
    RESOURCE_FILE, /* a block, which the resolver also opens as a stream or a database */
    RESOURCE_LINK,
} ResourceType;

/* How something is opened. CREATE: a file, if missing. NEW: a file, and an error if there is
 * something. EMPTY: cut to size 0. END: always write there. The last four need WRITE, which can read
 * too. */
enum {
    OPEN_READ = 0,
    OPEN_WRITE = 1,
    OPEN_CREATE = 2,
    OPEN_NEW = 4,
    OPEN_EMPTY = 8,
    OPEN_END = 16,
};

typedef struct Resource Resource;

typedef enum { DB_NULL, DB_BOOL, DB_INT, DB_DECIMAL, DB_TEXT, DB_LIST, DB_OBJECT } DbType;

typedef struct {
    DbType type;
    bool boolean;
    int64_t integer;
    double decimal;
    char *text; /* memory of who asks. With text_size 0 it isn't written */
    size_t text_size;
} DbValue;

/* `get` answers with a text. ERROR_BAD_REQUEST if it and its zero don't fit; text_size is then what
 * they need. */
Error db_value_set_text(DbValue *value, const char *text);

typedef enum { DB_SET = 1, DB_REMOVE, DB_MOVE } DbAction;

/* One of the changes of `update`. In keys, "~1" is a "/" inside a name, and "~0" a "~". */
typedef struct {
    DbAction action; /* 0 ends the list */
    const char *key;
    DbValue value;       /* DB_SET. DB_LIST or DB_OBJECT: an empty one */
    Resource *to;        /* DB_MOVE: the folder it goes to, of the same device. Maybe the same */
    const char *new_key; /* DB_MOVE */
    bool replace;        /* DB_MOVE: may take the place of another */
} DbChange;

/* What `list` tells of each name. */
typedef struct {
    ResourceType type;
    uint64_t size;   /* bytes; 0 for what has no size */
    int64_t changed; /* microseconds since 1970, UTC */
    bool executable, read_only;
} Details;

/* Who asked for a list. */
typedef struct Names Names;
struct Names {
    Error (*add)(Names *names, const char *name, const Details *details);
};

/* `list` calls it for each name, and stops at an error, which it returns. details can be NULL. */
static inline Error names_add(Names *names, const char *name, const Details *details)
{
    return names->add(names, name, details);
}

/* What is at a path. The module fills in the functions that this one has; it belongs to the module
 * and stays until its close. None of them waits for something to happen, and all may run in any
 * thread. */
struct Resource {
    ResourceType type;

    /* A database or folder. inside: "" for all of it. list and get may run several at once. */
    Error (*list)(Resource *resource, const char *inside, Names *names);
    Error (*get)(Resource *resource, const char *key, DbValue *value);
    /* Checks all the changes before it makes the first. */
    Error (*update)(Resource *resource, const DbChange *changes);

    /* A stream. ERROR_NOTHING_NOW: nothing to read, or no room, now. */
    Error (*read)(Resource *resource, uint64_t *position, void *to, size_t size, size_t *got);
    Error (*write)(Resource *resource, const void *from, size_t size, size_t *written);

    /* A block or file. Fewer bytes than asked: its end. */
    Error (*read_at)(Resource *resource, uint64_t position, void *to, size_t size, size_t *got);
    Error (*write_at)(Resource *resource, uint64_t position, const void *from, size_t size,
                      size_t *written);
    Error (*size)(Resource *resource, uint64_t *size);
    Error (*resize)(Resource *resource, uint64_t size);
    Error (*flush)(Resource *resource);
    Error (*map)(Resource *resource, void **memory);

    /* A link: where it leads. ERROR_BAD_REQUEST if that and its zero don't fit: 1,024 bytes are
     * always enough. */
    Error (*target)(Resource *resource, char *path, size_t size);

    /* Nobody has it open any more. Can be NULL. */
    void (*close)(Resource *resource);
};

#endif
