/* The libraries of a program: where they are, in what order they are loaded, and what is wrong with them. */
#include "libraries.h"

#include <stdio.h>
#include <string.h>

#include "log.h"
#include "process_internal.h"
#include "resolver.h"

/* One file, while the libraries are gathered. */
typedef struct {
    CodeFile code;    /* its path too. Both are NULL: nothing is here yet */
    size_t needed_by; /* the place of the first one that needed it */
    size_t next;      /* which of its own needs comes next */
    bool done;        /* all that it needs is in the order */
} Found;

typedef struct {
    Found found[CODE_FILES_MOST]; /* the program first, then as they are found */
    size_t count;
    size_t order[CODE_FILES_MOST]; /* their places in found, those that are done */
    size_t order_count;
    int parent;
} Gathering;

static const char *const folders[] = { "/rom/lib/", "/sd/lib/" }; /* in this order */
#define FOLDERS (sizeof folders / sizeof folders[0])

/* ---- What the log says ---- */

/* Who needs it, in a sentence about the program. */
static const char *who_needs(const Gathering *g, size_t by)
{
    return by == 0 ? "it" : g->found[by].code.name;
}

static CodeStatus tell_missing(const Gathering *g, size_t by, const char *name)
{
    log_error("program", "cannot start %s: no library %s, which %s needs", g->found[0].code.name, name,
              who_needs(g, by));
    return CODE_NO_LIBRARY;
}

static CodeStatus tell_wrong(const Gathering *g, size_t by, const char *name, const char *what)
{
    log_error("program", "cannot start %s: %s, which %s needs: %s", g->found[0].code.name, name,
              who_needs(g, by), what);
    return CODE_NO_LIBRARY;
}

static CodeStatus tell_circle(const Gathering *g, size_t by, const char *name)
{
    log_error("program", "cannot start %s: %s and %s need each other", g->found[0].code.name, name,
              g->found[by].code.name);
    return CODE_NO_LIBRARY;
}

/* ---- One library ---- */

/* The path of this library in the folder with this number, to be freed, or NULL: no memory. */
static char *make_path(const char *name, size_t folder)
{
    const char *before = *name == '/' ? "" : folders[folder];
    size_t size = strlen(before) + strlen(name) + 1;
    char *path = mem_alloc(size);

    if (path)
        snprintf(path, size, "%s%s", before, name);
    return path;
}

/* Its place in found, or count. */
static size_t find_path(const Gathering *g, const char *path)
{
    size_t i = 1;

    while (i < g->count && strcmp(g->found[i].code.path, path) != 0)
        i++;
    return i;
}

static const char *what_is_wrong(const CodeFile *file)
{
    switch (code_check(file->content, file->size, CODE_LIBRARY)) {
    case CODE_OK: return NULL;
    case CODE_OTHER_PLATFORM: return "is for another platform";
    default: break;
    }
    return code_check(file->content, file->size, CODE_PROGRAM) == CODE_OK ? "is a program, not a library"
                                                                         : "is damaged";
}

/* The answer to an error of reading it, and the line in the log. */
static CodeStatus tell_unread(const Gathering *g, size_t by, const char *name, Error e)
{
    switch (e) {
    case ERROR_NO_MEMORY: return CODE_NO_MEMORY;
    case ERROR_STOPPED: return CODE_REFUSED;
    case ERROR_NOT_A_PROGRAM: return tell_wrong(g, by, name, "is not a file");
    default: return tell_wrong(g, by, name, error_text(e));
    }
}

/* Reads the library and adds it after the others. ERROR_FILE_NOT_FOUND isn't told, since it may be in the next
 * folder; *status is the answer to all other errors. */
static Error add(Gathering *g, size_t by, const char *name, const char *path, CodeStatus *status)
{
    void *content;
    size_t size;
    Error e;

    if (!process_may_start(g->parent)) {
        *status = CODE_REFUSED;
        return ERROR_STOPPED;
    }
    e = process_read_file(path, g->parent, &content, &size);
    if (e != OK) {
        if (e != ERROR_FILE_NOT_FOUND)
            *status = tell_unread(g, by, name, e);
        return e;
    }
    const CodeFile file = { .name = name, .path = path, .content = content, .size = size };
    const char *wrong = what_is_wrong(&file);
    if (!wrong && g->count == CODE_FILES_MOST)
        wrong = "more than 16 libraries";
    if (wrong) {
        *status = tell_wrong(g, by, name, wrong);
        mem_free(content);
        return ERROR_NOT_A_PROGRAM;
    }
    g->found[g->count++] = (Found){ .code = file, .needed_by = by };
    return OK;
}

/* Finds what the file at `by` needs with this name. *at: its place in found, which is the last one if it is
 * new. */
static CodeStatus find_library(Gathering *g, size_t by, const char *name, size_t *at)
{
    const size_t places = *name == '/' ? 1 : FOLDERS;

    if (!*name || (*name != '/' && strchr(name, '/')))
        return tell_wrong(g, by, name, error_text(ERROR_FILE_BAD_NAME));
    for (size_t i = 0; i < places; i++) {
        CodeStatus status = CODE_OK;
        char *path = make_path(name, i);

        if (!path)
            return CODE_NO_MEMORY;
        *at = find_path(g, path);
        if (*at < g->count) {
            mem_free(path);
            if (*name != '/') /* the loader knows it by its path too */
                g->found[*at].code.name = name;
            return CODE_OK;
        }
        Error e = add(g, by, name, path, &status);
        if (e == OK)
            return CODE_OK;
        mem_free(path);
        if (e != ERROR_FILE_NOT_FOUND)
            return status;
    }
    return tell_missing(g, by, name);
}

/* ---- All of them ---- */

/* Goes from each file to what it needs, and back once it has all. Without recursion, which would take the stack of
 * whoever starts the program. */
static CodeStatus find_all(Gathering *g)
{
    size_t at = 0;

    for (;;) {
        Found *f = &g->found[at];
        const char *name = code_needs(f->code.content, f->code.size, f->next++);
        size_t count = g->count, needed;

        if (!name) {
            f->done = true;
            g->order[g->order_count++] = at;
            if (at == 0)
                return CODE_OK;
            at = f->needed_by;
            continue;
        }
        CodeStatus status = find_library(g, at, name, &needed);
        if (status != CODE_OK)
            return status;
        if (needed == count)
            at = needed;
        else if (!g->found[needed].done)
            return tell_circle(g, at, name);
    }
}

static char *join_paths(const Libraries *libraries)
{
    size_t size = 1;

    for (size_t i = 1; i < libraries->count; i++)
        size += strlen(libraries->files[i].path) + 1;
    char *paths = mem_alloc(size), *to = paths;
    if (!paths)
        return NULL;
    for (size_t i = 1; i < libraries->count; i++) {
        size_t length = strlen(libraries->files[i].path);

        memcpy(to, libraries->files[i].path, length + 1);
        to += length + 1;
    }
    *to = '\0';
    return paths;
}

static void free_library(const CodeFile *file)
{
    mem_free((void *)file->content);
    mem_free((void *)file->path);
}

/* The program is the last one done, and goes first. */
static Libraries *put_in_order(const Gathering *g)
{
    Libraries *libraries = mem_alloc(sizeof *libraries);

    if (!libraries)
        return NULL;
    *libraries = (Libraries){ .count = g->count };
    libraries->files[0] = g->found[0].code;
    for (size_t i = 0; i + 1 < g->order_count; i++)
        libraries->files[i + 1] = g->found[g->order[i]].code;
    libraries->paths = join_paths(libraries);
    if (!libraries->paths) {
        mem_free(libraries);
        return NULL;
    }
    return libraries;
}

CodeStatus libraries_gather(const char *name, const void *file, size_t size, int parent, Libraries **libraries)
{
    Gathering *g = mem_alloc(sizeof *g);

    if (!g)
        return CODE_NO_MEMORY;
    *g = (Gathering){ .parent = parent, .count = 1,
                      .found[0].code = { .name = name, .content = file, .size = size } };
    CodeStatus status = find_all(g);
    if (status == CODE_OK) {
        *libraries = put_in_order(g);
        if (!*libraries)
            status = CODE_NO_MEMORY;
    }
    if (status != CODE_OK)
        for (size_t i = 1; i < g->count; i++)
            free_library(&g->found[i].code);
    mem_free(g);
    return status;
}

void libraries_free(Libraries *libraries)
{
    for (size_t i = 1; i < libraries->count; i++)
        free_library(&libraries->files[i]);
    mem_free(libraries->paths);
    mem_free(libraries);
}

const char *libraries_path(const char *paths, size_t index)
{
    if (!paths)
        return NULL;
    while (*paths && index-- > 0)
        paths += strlen(paths) + 1;
    return *paths ? paths : NULL;
}
