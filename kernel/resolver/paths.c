/* From a path to what is there: cleaning it, and following its links. */
#include <stdio.h>
#include <string.h>

#include "part.h"
#include "places.h"

#define LINKS 8      /* followed for one path */
#define LONGEST 1023 /* bytes of a path */

/* A clean path while it is walked: "" for "/", or "/" before each name and none at the end. */
typedef struct {
    char text[LONGEST + 1];
    size_t length;
} Path;

/* Where the name of a link is in a Path, from its "/". end is 0 if there is none. */
typedef struct {
    size_t start, end;
} LinkPlace;

/* Adds the names of the text, without "." and empty ones; ".." removes the name before it, if there
 * is one. The path never gets longer than limit, and gets no final zero. */
static Error add_names(Path *p, const char *names, size_t limit)
{
    while (*names) {
        size_t length = strcspn(names, "/");

        if (length == 2 && names[0] == '.' && names[1] == '.') {
            while (p->length > 0 && p->text[--p->length] != '/')
                ;
        } else if (length > 0 && !(length == 1 && names[0] == '.')) {
            if (length >= limit - p->length) /* with its "/" */
                return ERROR_FILE_BAD_NAME;
            p->text[p->length++] = '/';
            memcpy(p->text + p->length, names, length);
            p->length += length;
        }
        names += length + (names[length] == '/');
    }
    return OK;
}

/* Puts the target in the place of the link's name. The names after it wait at the end of the
 * buffer, so that no second one is needed. */
static Error follow(Path *p, const LinkPlace *link, const char *target)
{
    size_t rest = p->length - link->end;
    char *waiting = p->text + LONGEST - rest;

    memmove(waiting, p->text + link->end, rest + 1);
    p->length = target[0] == '/' ? 0 : link->start;
    Error e = add_names(p, target, LONGEST - rest);
    if (e != OK)
        return e;
    memmove(p->text + p->length, waiting, rest + 1);
    p->length += rest;
    return OK;
}

/* ---- Opening ---- */

/* If it is a link, puts its target in `target` and closes it. */
static Error read_link(OpenResource **open, char target[LONGEST + 1], bool *is_link)
{
    Resource *resource;
    Error e = resolver_begin(*open, &resource);

    *is_link = false;
    if (e == OK) {
        *is_link = resource->type == RESOURCE_LINK;
        if (*is_link)
            e = resource->target(resource, target, LONGEST + 1);
        resolver_end(*open);
    }
    if (e != OK || *is_link) {
        resolver_close(*open);
        *open = NULL;
    }
    return e;
}

/* Opens the first `end` bytes of the path. link->end is 0 if that isn't a link. */
static Error open_until(Path *p, size_t end, unsigned how, OpenResource **open, size_t *from,
                        char *target, LinkPlace *link)
{
    bool is_link = false;
    char after = p->text[end];

    *link = (LinkPlace){ 0 };
    p->text[end] = '\0';
    Error e = places_open(p->text, how, open, from);
    if (e == OK)
        e = read_link(open, target, &is_link);
    if (e == OK && is_link)
        *link = (LinkPlace){ (size_t)(strrchr(p->text, '/') - p->text), end };
    p->text[end] = after;
    return e;
}

/* Opens the path, or gives the first link in it, and then nothing is open. */
static Error walk(Path *p, unsigned how, OpenResource **open, char *target, LinkPlace *link)
{
    size_t end;
    Error e = open_until(p, p->length, how, open, &end, target, link);

    if (e != ERROR_FILE_IS_LINK)
        return e;
    /* Before the last name, but the module doesn't say where. */
    while (end < p->length) {
        end += 1 + strcspn(p->text + end + 1, "/");
        e = open_until(p, end, OPEN_READ, open, &(size_t){ 0 }, target, link);
        if (e != OK || link->end)
            return e == ERROR_FILE_IS_LINK ? ERROR_FILE_NOT_FOUND : e;
        resolver_close(*open);
        *open = NULL;
    }
    return ERROR_FILE_NOT_FOUND; /* somebody is changing it */
}

/* Afterwards p is the path without links. */
static Error open_path(Path *p, const char *path, unsigned how, OpenResource **open)
{
    char target[LONGEST + 1];
    LinkPlace link;

    *open = NULL;
    p->length = 0;
    if (path[0] != '/')
        return ERROR_FILE_BAD_NAME;
    Error e = add_names(p, path, LONGEST);
    p->text[p->length] = '\0';
    for (int links = 0; e == OK; links++) {
        e = walk(p, how, open, target, &link);
        if (e != OK || link.end == 0)
            return e;
        if (links == LINKS)
            return ERROR_FILE_TOO_MANY_LINKS;
        e = follow(p, &link, target);
    }
    return e;
}

Error resolver_open(const char *path, unsigned how, OpenResource **open)
{
    Path p;

    *open = NULL;
    if (how > (OPEN_WRITE | OPEN_CREATE | OPEN_NEW | OPEN_EMPTY | OPEN_END) ||
        (how && !(how & OPEN_WRITE)))
        return ERROR_BAD_REQUEST;
    return open_path(&p, path, how, open);
}

/* ---- The action find ---- */

static const char *const type_names[] = {
    [RESOURCE_DATABASE] = "database", [RESOURCE_FOLDER] = "folder", [RESOURCE_STREAM] = "stream",
    [RESOURCE_BLOCK] = "block",       [RESOURCE_FILE] = "file",     [RESOURCE_LINK] = "link",
};

Error paths_find(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    const char *path = arguments[0].text;
    Path p;
    OpenResource *open;
    Resource *resource;
    Error e = open_path(&p, path, OPEN_READ, &open);

    (void)part;
    if (e != OK)
        return e;
    e = resolver_begin(open, &resource);
    if (e == OK) {
        const char *type = type_names[resource->type];
        const char *real = p.length ? p.text : "/";

        resolver_end(open);
        if (strcmp(path, real) == 0)
            snprintf(answer, size, "%s: %s", path, type);
        else
            snprintf(answer, size, "%s: %s, at %s", path, type, real);
    }
    resolver_close(open);
    return e;
}
