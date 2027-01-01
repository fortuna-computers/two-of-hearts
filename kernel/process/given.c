#include "given.h"

#include <string.h>

#include "ipc.h"
#include "process_internal.h"
#include "program-memory.h"
#include "resolver.h"

/* What a folder of `ipc` holds. */
typedef struct {
    GivenThing thing; /* first */
    Shared *shared;   /* one user of it */
} GivenShared;

/* ---- Giving ---- */

static void end_given(GivenThing *thing, bool save)
{
    shared_end(((GivenShared *)thing)->shared, save);
    mem_free(thing);
}

static ResourceType opens_as(HandleType type)
{
    return type == HANDLE_STREAM  ? RESOURCE_STREAM
           : type == HANDLE_BLOCK ? RESOURCE_BLOCK
                                  : RESOURCE_DATABASE;
}

/* Cuts the path before its last name, which it returns; "" if it has none. The folder stays in *folder. */
static const char *cut_last_name(char *path, const char **folder)
{
    size_t length = strlen(path);

    while (length > 0 && path[length - 1] == '/')
        path[--length] = '\0';
    char *slash = strrchr(path, '/');
    *folder = slash && slash != path ? path : "/";
    if (!slash)
        return "";
    *slash = '\0';
    return slash + 1;
}

static Error put_in_folder(char *path, GivenThing *thing)
{
    const char *folder;
    const char *name = cut_last_name(path, &folder);
    OpenResource *open;
    Resource *resource;

    if (!*name)
        return ERROR_FILE_BAD_NAME;
    Error e = resolver_open(folder, OPEN_WRITE, &open);
    if (e != OK)
        return e;
    e = resolver_begin(open, &resource);
    if (e == OK) {
        e = resource->type == RESOURCE_FOLDER ? created_folder_give(resource, name, thing)
                                              : ERROR_FILE_NOT_FOLDER;
        resolver_end(open);
    }
    resolver_close(open);
    return e;
}

/* Changes the path. */
static Error give(Process *process, long handle, char *path)
{
    Shared *shared = handle_share(process, handle);

    if (!shared)
        return handle_is_keys(process, handle) ? ERROR_WRONG_TYPE : ERROR_BAD_REQUEST;
    GivenShared *given = mem_alloc(sizeof *given);
    Error e = ERROR_NO_MEMORY;
    if (given) {
        *given = (GivenShared){ .thing = { .opens_as = opens_as(shared_type(shared)), .end = end_given },
                                .shared = shared };
        e = put_in_folder(path, &given->thing);
    }
    if (e != OK) {
        mem_free(given);
        shared_leave(process, shared);
    }
    return e;
}

long call_res_give(ProcessThread *thread, const long args[6])
{
    Error e;
    char *path = copy_path_in(thread, (const char *)args[1], &e);

    if (path)
        e = give(thread->process, args[0], path);
    mem_free(path);
    return error_for_program(e);
}

/* ---- Taking ---- */

typedef struct {
    Process *process;
    unsigned how;
    HandleType type;
    long *handle;
    GivenThing *taken;
} Taking;

/* With the lock of `ipc`. */
static Error accept(GivenThing *thing, void *arg)
{
    Taking *t = arg;
    Shared *shared = ((GivenShared *)thing)->shared;

    if (shared_type(shared) != t->type)
        return ERROR_WRONG_TYPE;
    if (t->how & (OPEN_EMPTY | OPEN_END)) /* the giver has opened it already */
        return ERROR_NOT_SUPPORTED;
    if ((t->how & OPEN_WRITE) && !shared_may_write(shared))
        return ERROR_FILE_READ_ONLY;
    t->taken = thing;
    return handle_add_shared(t->process, shared, t->handle);
}

Error given_open(Process *process, const char *path, unsigned how, HandleType type, long *handle)
{
    Taking taking = { .process = process, .how = how, .type = type, .handle = handle };
    OpenResource *open;
    Resource *resource;
    Error e = resolver_open(path, OPEN_READ, &open);

    if (e != OK)
        return e;
    e = resolver_begin(open, &resource);
    if (e == OK) {
        e = resource->type == RESOURCE_GIVEN ? created_given_take(resource, accept, &taking)
                                             : ERROR_WRONG_TYPE;
        resolver_end(open);
    }
    resolver_close(open);
    if (e == OK)
        mem_free(taking.taken);
    return e;
}
