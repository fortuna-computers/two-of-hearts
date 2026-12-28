#include "resolver.h"

#include <stdio.h>
#include <string.h>

#include "kernel.h"
#include "part.h"

#define PATHS 64
#define FOLDERS 64
#define LINKS 8       /* followed for one path */
#define LONGEST 1023  /* bytes of a path */

/* A registered path. */
typedef struct Registered Registered;
struct Registered {
    const char *path; /* NULL: free */
    const char *name; /* the last one of the path */
    int folder;       /* the one it is in */
    const Row *what;
    RowType type; /* of what, for the values */
    Registered *next;
};

/* A folder above a registered path, such as /dev. Its number is its place in the array. */
typedef struct {
    const char *name; /* not ended by a zero: it is a piece of a registered path */
    size_t length;
    int parent;
} OwnFolder;

/* A clean path while it is walked: "" for "/", or "/" before each name and none at the end. */
typedef struct {
    char text[LONGEST + 1];
    size_t length;
} Path;

/* Where the name of a link is in a Path, from its "/". end is 0 if there is none. */
typedef struct {
    size_t start, end;
} LinkPlace;

static Error find_own(int folder, const char *name, Found *found);

static const Row own_folder = { .type = ROW_DATABASE, .find = find_own };

static Lock resolver_lock; /* covers all below */
static Registered paths[PATHS];
static Registered *first; /* in the order they were added */
static OwnFolder folders[FOLDERS] = { { "", 0, -1 } }; /* the first is "/" */
static int folder_count = 1;                           /* they are never removed */

/* ---- What is registered. With the lock held ---- */

static int find_folder(int parent, const char *name, size_t length)
{
    for (int i = 1; i < folder_count; i++)
        if (folders[i].parent == parent && folders[i].length == length &&
            memcmp(folders[i].name, name, length) == 0)
            return i;
    return -1;
}

/* The number of the folder that the path is in, which is made if needed. Sets *name to the last
 * name of the path. */
static int make_folders(const char *path, const char **name)
{
    int folder = 0;
    const char *start = path + 1, *end;

    for (; (end = strchr(start, '/')); start = end + 1) {
        size_t length = (size_t)(end - start);
        int next = find_folder(folder, start, length);

        if (next < 0) {
            if (folder_count == FOLDERS)
                kernel_crash("resolver_add: %s: more than %d folders", path, FOLDERS);
            next = folder_count++;
            folders[next] = (OwnFolder){ start, length, folder };
        }
        folder = next;
    }
    *name = start;
    return folder;
}

static bool is_inside(const char *path, const char *above)
{
    size_t length = strlen(above);

    return strncmp(path, above, length) == 0 && path[length] == '/';
}

static void check_free(const char *path)
{
    for (const Registered *r = first; r; r = r->next) {
        if (strcmp(path, r->path) == 0)
            kernel_crash("resolver_add: %s is there already", path);
        if (is_inside(path, r->path) || is_inside(r->path, path))
            kernel_crash("resolver_add: %s and %s: one is inside the other", path, r->path);
    }
}

/* The find of the resolver's own folders. A path that was added where a folder was left hides it. */
static Error find_own(int folder, const char *name, Found *found)
{
    lock(&resolver_lock);
    for (const Registered *r = first; r && !found->what; r = r->next)
        if (r->folder == folder && strcmp(r->name, name) == 0) {
            found->what = r->what;
            found->item = 0;
        }
    if (!found->what) {
        int number = find_folder(folder, name, strlen(name));

        if (number > 0) {
            found->what = &own_folder;
            found->item = number;
        }
    }
    unlock(&resolver_lock);
    return found->what ? OK : ERROR_FILE_NOT_FOUND;
}

/* ---- Adding and removing ---- */

static void check_path(const char *path)
{
    const char *name = path;

    while (*name == '/') {
        size_t length = strcspn(++name, "/");

        if (length == 0 || (length == 1 && name[0] == '.') ||
            (length == 2 && name[0] == '.' && name[1] == '.'))
            break;
        name += length;
        if (!*name)
            return;
    }
    kernel_crash("resolver_add: \"%s\" isn't a full, clean path", path);
}

void resolver_add(const char *path, const Row *what)
{
    Registered *new = paths, **last = &first;

    check_path(path);
    if (what->type == ROW_LINK)
        kernel_crash("resolver_add: %s: a row can't be a link, only what find gives", path);
    lock(&resolver_lock);
    check_free(path);
    while (new < paths + PATHS && new->path)
        new++;
    if (new == paths + PATHS)
        kernel_crash("resolver_add: %s: more than %d paths", path, PATHS);
    *new = (Registered){ .path = path, .what = what, .type = what->type };
    new->folder = make_folders(path, &new->name);
    while (*last)
        last = &(*last)->next;
    *last = new;
    unlock(&resolver_lock);
}

void resolver_remove(const char *path)
{
    Registered **link = &first;

    lock(&resolver_lock);
    while (*link && strcmp((*link)->path, path) != 0)
        link = &(*link)->next;
    if (!*link)
        kernel_crash("resolver_remove: %s isn't there", path);
    Registered *old = *link;
    *link = old->next;
    old->path = NULL;
    unlock(&resolver_lock);
}

/* ---- The text of a path ---- */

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

/* ---- Finding ---- */

/* Goes from a folder, which is what was found so far, to what has this name in it. */
static Error enter(const Path *p, const char *name, Found *found)
{
    const Row *folder = found->what;
    int item = found->item;

    for (const Row *row = folder->keys; row && row->name; row++)
        if (strcmp(row->name, name) == 0) {
            if (row->type == ROW_LINK)
                kernel_crash("resolver: %s: a row can't be a link, only what find gives", p->text);
            found->what = row;
            return OK;
        }
    if (!folder->find)
        return ERROR_FILE_NOT_FOUND;
    found->what = NULL;
    Error e = folder->find(item, name, found);
    if (e == OK && !found->what)
        kernel_crash("resolver: %s: its find said ok and gave nothing", p->text);
    return e;
}

/* Only the beginning of the path, up to end. */
static Error info_until(Volume *v, const char *path, char *end, FileInfo *info)
{
    char after = *end;

    *end = '\0';
    Error e = volume_file_info(v, path, info);
    *end = after;
    return e;
}

/* The volume said that a link is in the middle: sets *end to the end of the first one's name. */
static Error find_link(Volume *v, char *path, char **end)
{
    FileInfo info;

    for (*end = path;; (*end)++) {
        *end += strcspn(*end, "/");
        Error e = info_until(v, path, *end, &info);
        if (e == OK && info.type == FILE_LINK)
            return OK;
        if (e == ERROR_FILE_IS_LINK || (e == OK && !**end))
            return ERROR_FILE_NOT_FOUND; /* somebody is changing it */
        if (e != OK)
            return e;
    }
}

/* path is inside the volume that was found, and at the end of p. */
static Error look_in_volume(Path *p, char *path, Found *found, LinkPlace *link)
{
    Volume *v = found->what->volume;
    char *end = p->text + p->length;
    FileInfo info;
    Error e = volume_file_info(v, path, &info);

    if (e == OK && info.type != FILE_LINK) {
        strcpy(found->inside, path);
        return OK;
    }
    if (e == ERROR_FILE_IS_LINK)
        e = find_link(v, path, &end);
    if (e != OK)
        return e;

    char after = *end;
    *end = '\0';
    e = volume_read_link(v, path, found->inside, sizeof found->inside);
    link->start = (size_t)(strrchr(p->text, '/') - p->text);
    link->end = (size_t)(end - p->text);
    *end = after;
    return e == ERROR_BAD_REQUEST ? ERROR_FILE_NOT_FOUND : e; /* it isn't a link any more */
}

/* Goes along the path until its end, or until a link, whose target is then in found->inside. */
static Error walk(Path *p, Found *found, LinkPlace *link)
{
    char *at = p->text; /* the "/" before the next name, or the end */

    *link = (LinkPlace){ 0 };
    found->what = &own_folder;
    found->item = 0;
    found->inside[0] = '\0';
    while (*at && found->what->type == ROW_DATABASE) {
        char *name = at + 1, *end = name + strcspn(name, "/"), after = *end;

        *end = '\0';
        Error e = enter(p, name, found);
        *end = after;
        if (e != OK)
            return e;
        if (found->what->type == ROW_LINK) {
            link->start = (size_t)(at - p->text);
            link->end = (size_t)(end - p->text);
            return OK;
        }
        at = end;
    }
    if (found->what->type == ROW_VOLUME)
        return look_in_volume(p, *at ? at + 1 : at, found, link);
    return *at ? ERROR_FILE_NOT_FOLDER : OK;
}

static Error find(const char *path, Found *found)
{
    Path p = { .length = 0 };
    LinkPlace link;

    if (path[0] != '/')
        return ERROR_FILE_BAD_NAME;
    Error e = add_names(&p, path, LONGEST);
    p.text[p.length] = '\0';
    for (int links = 0; e == OK; links++) {
        e = walk(&p, found, &link);
        if (e != OK || link.end == 0)
            return e;
        if (links == LINKS)
            return ERROR_FILE_TOO_MANY_LINKS;
        e = follow(&p, &link, found->inside);
    }
    return e;
}

Error resolver_find(const char *path, Found *found)
{
    Error e = find(path, found);

    if (e != OK)
        found->what = NULL;
    return e;
}

/* ---- The part ---- */

static const char *const type_names[] = {
    [ROW_DATABASE] = "database", [ROW_STREAM] = "stream", [ROW_BLOCK] = "block",
    [ROW_LINK] = "link",         [ROW_VOLUME] = "files",  NULL,
};

static const Value path_values[] = {
    { "path", VALUE_TEXT_POINTER, .offset = offsetof(Registered, path) },
    { "type", VALUE_NAMED, .offset = offsetof(Registered, type), .names = type_names },
    { 0 },
};

static const Value values[] = {
    { "paths", VALUE_LIST, .where = &first, .next = offsetof(Registered, next),
      .item = path_values, .help = "what the modules have registered" },
    { 0 },
};

/* Where this row is registered, or NULL. */
static const char *path_of(const Row *what)
{
    const char *path = NULL;

    lock(&resolver_lock);
    for (const Registered *r = first; r && !path; r = r->next)
        if (r->what == what)
            path = r->path;
    unlock(&resolver_lock);
    return path;
}

static void describe(const char *path, const Found *found, char *text, size_t size)
{
    const char *type = type_names[found->what->type];

    if (found->what->type == ROW_VOLUME) {
        const char *volume = path_of(found->what);

        snprintf(text, size, "%s: %s%s%s%s%s", path, type, volume ? " of " : "",
                 volume ? volume : "", found->inside[0] ? ", " : "", found->inside);
    } else if (found->item != 0 && found->what != &own_folder) {
        snprintf(text, size, "%s: %s, item %d", path, type, found->item);
    } else {
        snprintf(text, size, "%s: %s", path, type);
    }
}

static Error run_find(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    Found found;
    Error e = resolver_find(arguments[0].text, &found);

    (void)part;
    if (e == OK)
        describe(arguments[0].text, &found, answer, size);
    return e;
}

static const Value find_arguments[] = {
    { "path", VALUE_TEXT, .help = "such as /tmp" },
    { 0 },
};

static const Action actions[] = {
    { "find", find_arguments, "says what is at a path", .run = run_find },
    { 0 },
};

static Part part = {
    .name = "resolver", .lock = &resolver_lock, .values = values, .actions = actions
};

void resolver_init(void)
{
    lock_init(&resolver_lock);
    part_register(&part);
}
