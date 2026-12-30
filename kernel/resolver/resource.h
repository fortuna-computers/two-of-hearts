/* What a module gives the resolver: resources, each with its own functions.
 * Full description: doc/internals/resolver.md */
#ifndef RESOURCE_H
#define RESOURCE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"
#include "resolver/db-value.h"

#define NAME_SIZE 766 /* 255 characters in UTF-8, and the final zero */
#define SENDER_SIZE 64 /* who sent a message, with the final zero */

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

/* What `list` tells of each name, and `details` of what is open. */
typedef struct {
    ResourceType type;
    uint64_t size;   /* bytes; 0 for what has no size */
    int64_t changed; /* microseconds since 1970, UTC */
    bool executable, read_only;
    uint64_t id;     /* with device: which file or folder it is. May change on a rename. 0: unknown, as in
                      * a list, or removed */
    uint64_t device; /* of all that is on one card, or in /tmp. 0: not a file or folder of a module */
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

    /* Whether an open of it has finished, for those that take long, such as a connection. OK,
     * ERROR_NOTHING_NOW (not yet: the module calls resolver_ready when that changes), or why it failed.
     * Asked for each open as a stream or database, also when others have it open already, and by several
     * threads at once; nothing else is called for that open before the OK. If it is given up, the module
     * sees only the close. Can be NULL: open at once. */
    Error (*opened)(Resource *resource);

    /* A database or folder. inside: "" for all of it. list and get may run several at once. The key
     * "" of a database is asked too: ERROR_NOT_FOUND is as good as DB_OBJECT. */
    Error (*list)(Resource *resource, const char *inside, Names *names);
    Error (*get)(Resource *resource, const char *key, DbValue *value);
    /* Only of who keeps comments; without it, update never gets a DB_COMMENT. An empty text if there
     * is none. ERROR_BAD_REQUEST: it and its zero don't fit in size. *needed is what they need. */
    Error (*get_comment)(Resource *resource, const char *key, char *text, size_t size,
                         size_t *needed);
    /* Checks all the changes before it makes the first. */
    Error (*update)(Resource *resource, const DbChange *changes);

    /* A stream. ERROR_NOTHING_NOW: nothing to read, or no room, now; the module calls
     * resolver_ready when that changes. One read and one write at a time.
     * position: this reader's, 0 at first; the module says what it counts, and moves it.
     * ERROR_STREAM_LOST: it was moved to the oldest that is left. ERROR_STREAM_MESSAGE_TOO_LONG:
     * *got is its length, and it stays. sender: SENDER_SIZE bytes, "" at first; NULL if nobody
     * asks. to NULL is a question: takes nothing, and OK if there is something, or else what a read
     * would say. */
    Error (*read)(Resource *resource, uint64_t *position, void *to, size_t size, size_t *got,
                  char *sender);
    /* Takes what fits, at least 1 byte, and is called again with the rest; a message is taken whole
     * or not at all. from NULL is a question: OK if there is room, for the largest message. */
    Error (*write)(Resource *resource, const void *from, size_t size, size_t *written);

    /* A block or file. Fewer bytes than asked: its end. */
    Error (*read_at)(Resource *resource, uint64_t position, void *to, size_t size, size_t *got);
    Error (*write_at)(Resource *resource, uint64_t position, const void *from, size_t size,
                      size_t *written);
    Error (*size)(Resource *resource, uint64_t *size);
    Error (*resize)(Resource *resource, uint64_t size);
    /* What was written survives a power cut when it returns. Of a folder: the changes of `update`; NULL if they do
     * already, or nothing here does. */
    Error (*flush)(Resource *resource);
    /* Its memory, which stays while it is open: from mapping_memory (mapping.h), or programs on the board
     * can't map it. */
    Error (*map)(Resource *resource, void **memory);

    /* A file. All its contents, or nothing: also after a power cut the file has the old ones or the
     * new ones. On the disk when it returns. The same file: who has it open sees the new contents,
     * and its name and marks stay. Without it, the file is read-only. */
    Error (*replace)(Resource *resource, const void *from, size_t size);
    /* Its name now, without the folder; name has NAME_SIZE bytes. ERROR_NOT_FOUND: it was removed. */
    Error (*name)(Resource *resource, char *name);

    /* A file or folder: what it is now, also after it was removed or renamed. The same as its folder tells;
     * after a removal the id is 0, and a folder has only its type and device. */
    Error (*details)(Resource *resource, Details *details);

    /* A link: where it leads. ERROR_BAD_REQUEST if that and its zero don't fit: 1,024 bytes are
     * always enough. */
    Error (*target)(Resource *resource, char *path, size_t size);

    /* Nobody has it open any more. Can be NULL. */
    void (*close)(Resource *resource);
};

#endif
