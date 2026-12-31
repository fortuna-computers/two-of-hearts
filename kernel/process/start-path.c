/* Starting the program that is in a file. */
#include <string.h>

#include "platform_limits.h"
#include "process_internal.h"
#include "resolver.h"

#define PIECE (64 * 1024) /* read at once; between two, the parent may have been stopped */

static Error error_of(CodeStatus status)
{
    switch (status) {
    case CODE_OK: return OK;
    case CODE_NO_LIBRARY: /* until the kernel finds libraries (8.5.3) */
    case CODE_NOT_A_PROGRAM: return ERROR_NOT_A_PROGRAM;
    case CODE_OTHER_PLATFORM: return ERROR_OTHER_PLATFORM;
    case CODE_NO_MEMORY: return ERROR_NO_MEMORY;
    case CODE_REFUSED: return ERROR_STOPPED;
    case CODE_TOO_MANY_ARGS: return ERROR_PROCESS_TOO_MANY_ARGS;
    }
    return ERROR_NOT_SUPPORTED;
}

/* ---- Reading the file ---- */

static Error get_size(OpenResource *open, uint64_t *size)
{
    Resource *file;
    Error e = resolver_begin(open, &file);

    if (e != OK)
        return e;
    e = file->type == RESOURCE_FILE ? file->size(file, size) : ERROR_NOT_A_PROGRAM;
    resolver_end(open);
    return e;
}

/* *size becomes less if the file is shorter now: the loader will say that it is cut. */
static Error read_all(OpenResource *open, int parent, char *to, size_t *size)
{
    size_t done = 0, got = 1;
    Resource *file;

    while (done < *size && got > 0) {
        size_t piece = *size - done < PIECE ? *size - done : PIECE;

        if (!process_may_start(parent))
            return ERROR_STOPPED;
        Error e = resolver_begin(open, &file);
        if (e != OK)
            return e;
        e = file->read_at(file, done, to + done, piece, &got);
        resolver_end(open);
        if (e != OK)
            return e;
        done += got;
    }
    *size = done;
    return OK;
}

/* The whole file, to be freed with mem_free. */
static Error read_file(const char *path, int parent, void **content, size_t *size)
{
    OpenResource *open;
    uint64_t length = 0;
    void *memory = NULL;
    Error e = resolver_open(path, OPEN_READ, &open);

    if (e != OK)
        return e;
    e = get_size(open, &length);
    if (e == OK) {
        size_t free = mem_free_size();

        if (free > MEMORY_KEPT_FREE && length <= free - MEMORY_KEPT_FREE)
            memory = mem_alloc((size_t)length + 1); /* also for an empty file */
        *size = (size_t)length;
        e = memory ? read_all(open, parent, memory, size) : ERROR_NO_MEMORY;
    }
    resolver_close(open);
    if (e != OK) {
        mem_free(memory);
        return e;
    }
    *content = memory;
    return OK;
}

/* ---- Starting it ---- */

/* The last part of the path, without ".prog". */
static void name_from_path(const char *path, char name[PROCESS_NAME_SIZE])
{
    static const char ending[] = ".prog";
    const char *slash = strrchr(path, '/'), *last = slash ? slash + 1 : path;
    size_t length = strlen(last), ending_length = sizeof ending - 1;

    if (length > ending_length && strcmp(last + length - ending_length, ending) == 0)
        length -= ending_length;
    if (length > PROCESS_NAME_SIZE - 1)
        length = PROCESS_NAME_SIZE - 1;
    memcpy(name, last, length);
    name[length] = '\0';
}

/* replaced: the process that turns into it, which is also the parent of what it inherits; number isn't used then.
 * NULL: a new one. */
static Error start_with(int parent, Process *replaced, const ProcessDescription *description,
                        const HeldResources *resources, int *number)
{
    char name[PROCESS_NAME_SIZE];
    void *file;
    size_t size;
    Error e = read_file(description->path, parent, &file, &size);
    if (e != OK)
        return e;
    name_from_path(description->path, name);
    const NewProcess new = {
        .name = name, .path = description->path, .parent = parent,
        .ends_with_parent = description->ends_with_parent, .file = file, .size = size,
        .arguments = { .args = description->args, .env = description->env,
                       .folder = description->folder },
        .resources = resources,
    };
    e = error_of(replaced ? process_load_next(replaced, &new) : process_load(&new, number));
    mem_free(file);
    return e;
}

static Error hold_and_start(int parent, Process *replaced, const ProcessDescription *description, int *number)
{
    HeldResources resources;

    if (!description->path || !description->args || !description->args[0])
        return ERROR_BAD_REQUEST;
    /* Before the file is read: another thread of the parent may close them meanwhile. */
    Error e = resources_hold(&resources, parent, description->resources,
                             description->resource_count);
    if (e != OK)
        return e;
    e = start_with(parent, replaced, description, &resources, number);
    resources_let_go(&resources);
    return e;
}

Error process_start_from(int parent, const ProcessDescription *description, int *number)
{
    return hold_and_start(parent, NULL, description, number);
}

Error process_replace_from(Process *process, const ProcessDescription *description)
{
    return hold_and_start(process->number, process, description, NULL);
}
