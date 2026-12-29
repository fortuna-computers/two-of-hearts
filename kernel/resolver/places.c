/* What is registered: the path that each device gets, what is open of it, and its going away. */
#include "places.h"

#include <stdio.h>
#include <string.h>

#include "kernel.h"
#include "part.h"
#include "platform.h"
#include "resolver/subscriptions.h"
#include "resolver/waits.h"

#define PATH_SIZE 48 /* "/dev/", the longest type, its number */
#define TYPE_MAX 32
#define WAIT_MS 1 /* between two looks at the calls that resolver_remove waits for */

/* A folder of the tree that a module answers for. */
typedef struct {
    char path[PATH_SIZE]; /* "": the resolver's own, or not mounted */
    size_t length;
    OpenCall *open;
    void *instance;
} Root;

struct Place {
    Root device, files; /* files: what resolver_mount gave */
    const char *type;   /* for the values */
    bool gone;          /* resolver_remove is waiting */
    unsigned calls;     /* functions of the module that are running, or about to */
    unsigned open_count; /* resources */
    OpenResource *open;
    Place *next;
    Lock turn; /* held during open and close, so that a pointer isn't given while it is closed */
};

struct OpenResource {
    Place *place;       /* NULL: the device is gone */
    Resource *resource; /* NULL: and it was closed */
    unsigned opens;
    Turns turns;        /* covered by the lock of waits.c */
    OpenResource *next; /* of the same place */
    Lock updating;
    FileDatabase *database;
    Mapping mapping;
};

/* The known types. All others are in /dev. */
static const struct {
    const char *type, *path;
} known[] = {
    { "process", "/proc" }, { "settings", "/settings" }, { "net", "/net" },
    { "share", "/share" },  { "tmp", "/tmp" },           { "rom", "/rom" },
};

static Lock places_lock; /* covers all below, all Places but their turn, and all OpenResources */
static Place *first; /* in the order they were added */

/* ---- The resolver's own folders, "/" and "/dev" ---- */

/* Adds the names that are directly in this folder, given without its final "/". */
static Error list_own(const char *folder, Names *names)
{
    static const Details details = { .type = RESOURCE_FOLDER };
    size_t length = strlen(folder);
    char path[PATH_SIZE] = "";
    Error e = OK;

    /* One name in each turn, since names_add runs without the lock: the next one after it. */
    for (;;) {
        char next[PATH_SIZE] = "";

        lock(&places_lock);
        for (const Place *p = first; p; p = p->next)
            for (const Root *r = &p->device; r; r = r == &p->device ? &p->files : NULL)
                if (strncmp(r->path, folder, length) == 0 && r->path[length] == '/' &&
                    !strchr(r->path + length + 1, '/') && strcmp(r->path, path) > 0 &&
                    (!next[0] || strcmp(r->path, next) < 0))
                    strcpy(next, r->path);
        unlock(&places_lock);
        if (length == 0 && strcmp("/dev", path) > 0 && (!next[0] || strcmp("/dev", next) < 0))
            strcpy(next, "/dev");
        if (!next[0])
            return OK;
        e = names_add(names, next + length + 1, &details);
        if (e != OK)
            return e;
        strcpy(path, next);
    }
}

static Error list_root(Resource *resource, const char *inside, Names *names)
{
    (void)resource;
    return *inside ? ERROR_NOT_FOUND : list_own("", names);
}

static Error list_dev(Resource *resource, const char *inside, Names *names)
{
    (void)resource;
    return *inside ? ERROR_NOT_FOUND : list_own("/dev", names);
}

static Error open_own(void *instance, const char *inside, unsigned how, Resource **resource)
{
    static Resource root = { .type = RESOURCE_FOLDER, .list = list_root };
    static Resource dev = { .type = RESOURCE_FOLDER, .list = list_dev };

    (void)instance;
    (void)how;
    if (*inside && strcmp(inside, "dev") != 0)
        return ERROR_FILE_NOT_FOUND;
    *resource = *inside ? &dev : &root;
    return OK;
}

static Place own = { .device = { .open = open_own } };

/* ---- Adding ---- */

static void check_type(const char *type)
{
    if (!type || !type[0] || type[0] == '.' || strchr(type, '/') || strlen(type) > TYPE_MAX)
        kernel_crash("resolver_add: \"%s\" can't be a type", type ? type : "");
}

/* With the lock. */
static bool is_taken(const char *path)
{
    for (const Place *p = first; p; p = p->next)
        if (strcmp(p->device.path, path) == 0 || strcmp(p->files.path, path) == 0)
            return true;
    return strcmp(path, "/dev") == 0;
}

/* With the lock. */
static void choose_path(Place *p, const char *type)
{
    char start[PATH_SIZE] = "";

    for (size_t i = 0; i < sizeof known / sizeof known[0]; i++)
        if (strcmp(type, known[i].type) == 0)
            strcpy(start, known[i].path);
    if (!start[0])
        snprintf(start, sizeof start, "/dev/%s", type);
    strcpy(p->device.path, start);
    for (unsigned number = 2; is_taken(p->device.path); number++)
        snprintf(p->device.path, sizeof p->device.path, "%.*s%u", PATH_SIZE - 11, start, number);
    p->device.length = strlen(p->device.path);
}

Place *resolver_add(const char *type, OpenCall *open, void *instance)
{
    check_type(type);
    Place *p = mem_alloc(sizeof *p), **last = &first;

    if (!p)
        return NULL;
    *p = (Place){ .type = type, .device = { .open = open, .instance = instance } };
    lock_init(&p->turn);
    lock(&places_lock);
    choose_path(p, type);
    while (*last)
        last = &(*last)->next;
    *last = p;
    unlock(&places_lock);
    return p;
}

void resolver_mount(Place *device, OpenCall *open, void *instance)
{
    const char *path = device->device.path + strlen("/dev");

    if (strncmp(device->device.path, "/dev/", 5) != 0)
        kernel_crash("resolver_mount: %s isn't in /dev", device->device.path);
    lock(&places_lock);
    if (device->files.open)
        kernel_crash("resolver_mount: %s is mounted already", device->device.path);
    if (is_taken(path))
        kernel_crash("resolver_mount: there is another %s", path);
    device->files = (Root){ .length = strlen(path), .open = open, .instance = instance };
    strcpy(device->files.path, path);
    unlock(&places_lock);
}

/* ---- Removing ---- */

/* When no function of the module is running any more. */
static void close_all(OpenResource *o)
{
    while (o) {
        OpenResource *next = o->next;

        if (o->resource->close)
            o->resource->close(o->resource);
        lock(&places_lock);
        o->resource = NULL;
        bool unused = o->opens == 0; /* closed meanwhile */
        unlock(&places_lock);
        if (unused)
            mem_free(o);
        o = next;
    }
}

void resolver_remove(Place *place)
{
    Place **link = &first;

    lock(&places_lock);
    while (*link && *link != place)
        link = &(*link)->next;
    if (!*link)
        kernel_crash("resolver_remove: it isn't there");
    *link = place->next;
    place->gone = true;
    for (OpenResource *o = place->open; o; o = o->next)
        waits_wake(o->resource);
    while (place->calls > 0) {
        unlock(&places_lock);
        thread_sleep(WAIT_MS);
        lock(&places_lock);
    }
    for (OpenResource *o = place->open; o; o = o->next)
        o->place = NULL;
    unlock(&places_lock);
    close_all(place->open);
    mem_free(place);
}

/* ---- Opening and closing ---- */

static bool is_at(const Root *r, const char *path)
{
    return r->open && strncmp(path, r->path, r->length) == 0 &&
           (path[r->length] == '/' || !path[r->length]);
}

/* Who has this path; its calls are one more. */
static Place *begin_place(const char *path, const Root **root)
{
    Place *found = &own;

    *root = &own.device;
    lock(&places_lock);
    for (Place *p = first; p && found == &own; p = p->next)
        if (is_at(&p->device, path) || is_at(&p->files, path)) {
            found = p;
            *root = is_at(&p->device, path) ? &p->device : &p->files;
        }
    found->calls++;
    unlock(&places_lock);
    return found;
}

static void end_place(Place *p)
{
    lock(&places_lock);
    p->calls--;
    unlock(&places_lock);
}

/* With the lock. NULL if nobody has it open. */
static OpenResource *find_open(const Place *p, const Resource *resource)
{
    OpenResource *o = p->open;

    while (o && o->resource != resource)
        o = o->next;
    return o;
}

/* With the lock. */
static void add_new(Place *p, Resource *resource, OpenResource *new)
{
    *new = (OpenResource){ .place = p, .resource = resource, .next = p->open };
    lock_init(&new->updating);
    lock_init(&new->mapping.lock);
    p->open = new;
    p->open_count++;
}

/* One more user of this resource: `new`, unless somebody has it open. */
static OpenResource *add_open(Place *p, Resource *resource, OpenResource *new)
{
    lock(&places_lock);
    OpenResource *o = find_open(p, resource);
    if (!o) {
        add_new(p, resource, new);
        o = new;
    }
    o->opens++;
    unlock(&places_lock);
    return o;
}

/* The module empties the file in its open, so what is mapped must be found before. The first open only
 * tells which resource it is. With the turn of the place, so nobody else opens or closes it. */
static Error open_to_empty(Place *p, const Root *root, const char *inside, unsigned how,
                           Resource **resource)
{
    OpenResource *o = NULL;
    Error e = root->open(root->instance, inside, OPEN_READ, resource);

    if (e == OK && *resource) {
        lock(&places_lock);
        o = find_open(p, *resource);
        unlock(&places_lock);
        if (!o && (*resource)->close)
            (*resource)->close(*resource);
    }
    *resource = NULL;
    if (!o) /* an error too: this open says which one it is */
        return root->open(root->instance, inside, how, resource);
    lock(&o->mapping.lock); /* or it could be mapped meanwhile */
    e = mapping_forbids_size(&o->mapping, 0)
            ? ERROR_BLOCK_MAPPED
            : root->open(root->instance, inside, how, resource);
    unlock(&o->mapping.lock);
    return e;
}

/* Is there anything open that could be the file to empty? Without this, each such open would be two.
 * OPEN_NEW finds no file, or fails. */
static bool may_be_mapped(Place *p, unsigned how)
{
    if (!(how & OPEN_EMPTY) || (how & OPEN_NEW))
        return false;
    lock(&places_lock);
    bool may_be = p->open;
    unlock(&places_lock);
    return may_be;
}

Error places_open(const char *path, unsigned how, OpenResource **open, size_t *from)
{
    const Root *root;
    OpenResource *new = mem_alloc(sizeof *new);
    Resource *resource = NULL;

    *open = NULL;
    if (!new)
        return ERROR_NO_MEMORY;
    Place *p = begin_place(path, &root);
    *from = root->length;
    lock(&p->turn);
    const char *inside = path + root->length + (path[root->length] == '/');
    Error e = may_be_mapped(p, how) ? open_to_empty(p, root, inside, how, &resource)
                                    : root->open(root->instance, inside, how, &resource);
    if (e == OK && !resource)
        kernel_crash("resolver: %s: its open said ok and gave nothing", path);
    if (e == OK)
        *open = add_open(p, resource, new);
    unlock(&p->turn);
    end_place(p);
    if (*open != new)
        mem_free(new);
    return e;
}

Error places_open_beside(OpenResource *beside, Resource *resource, OpenResource **open)
{
    OpenResource *new = mem_alloc(sizeof *new);

    *open = NULL;
    if (!new)
        return ERROR_NO_MEMORY;
    lock(&places_lock);
    Place *p = beside->place;
    bool here = p && !p->gone;
    if (here) {
        add_new(p, resource, new);
        new->opens = 1;
    }
    unlock(&places_lock);
    if (!here) {
        mem_free(new);
        return ERROR_GONE;
    }
    *open = new;
    return OK;
}

/* With the lock. True: that was the last user, and it is in no list any more. */
static bool leave(Place *p, OpenResource *o)
{
    OpenResource **link = &p->open;

    if (--o->opens > 0)
        return false;
    while (*link != o)
        link = &(*link)->next;
    *link = o->next;
    p->open_count--;
    return true;
}

void resolver_close(OpenResource *o)
{
    lock(&places_lock);
    Place *p = o->place;
    if (!p) {
        bool unused = --o->opens == 0 && !o->resource; /* or else resolver_remove frees it */
        unlock(&places_lock);
        if (unused)
            mem_free(o);
        return;
    }
    p->calls++;
    unlock(&places_lock);

    lock(&p->turn);
    lock(&places_lock);
    bool last = leave(p, o);
    unlock(&places_lock);
    if (last && o->resource->close)
        o->resource->close(o->resource);
    unlock(&p->turn);
    end_place(p);
    if (last)
        mem_free(o);
}

Error resolver_begin(OpenResource *o, Resource **resource)
{
    lock(&places_lock);
    bool here = o->place && !o->place->gone;
    if (here) {
        o->place->calls++;
        *resource = o->resource;
    }
    unlock(&places_lock);
    return here ? OK : ERROR_GONE;
}

void resolver_end(OpenResource *o)
{
    end_place(o->place); /* it can't go away during a call */
}

Lock *places_updating(OpenResource *o)
{
    return &o->updating;
}

FileDatabase **places_database(OpenResource *o)
{
    return &o->database;
}

Mapping *places_mapping(OpenResource *o)
{
    return &o->mapping;
}

Turns *places_turns(OpenResource *o)
{
    return &o->turns;
}

void places_hold(OpenResource *o)
{
    lock(&places_lock);
    o->opens++;
    unlock(&places_lock);
}

bool places_same_device(const OpenResource *one, const OpenResource *other)
{
    lock(&places_lock);
    bool same = one->place && one->place == other->place;
    unlock(&places_lock);
    return same;
}

/* ---- The part ---- */

static const Value place_values[] = {
    { "path", VALUE_TEXT, .offset = offsetof(Place, device.path) },
    { "files", VALUE_TEXT, .offset = offsetof(Place, files.path) },
    { "type", VALUE_TEXT_POINTER, .offset = offsetof(Place, type) },
    { "open", VALUE_UNSIGNED, .offset = offsetof(Place, open_count) },
    { 0 },
};

static const Value values[] = {
    { "places", VALUE_LIST, .where = &first, .next = offsetof(Place, next), .item = place_values,
      .help = "what the modules have registered, and where its files are" },
    { 0 },
};

static const Value path_arguments[] = {
    { "path", VALUE_TEXT, .help = "such as /tmp" },
    { 0 },
};

static const Value get_arguments[] = {
    { "path", VALUE_TEXT, .help = "a database or folder, such as /tmp" },
    { "key", VALUE_TEXT, .help = "such as a.txt/size; / for all of it" },
    { 0 },
};

static const Action actions[] = {
    { "find", path_arguments, "says what is at a path", .run = paths_find },
    { "get", get_arguments, "says what a key of a database or folder has", .run = database_show },
    { "read", path_arguments, "takes what a stream has now, or shows the start of a file",
      .run = stream_read_action },
    { 0 },
};

static Part part = {
    .name = "resolver", .lock = &places_lock, .values = values, .actions = actions
};

void resolver_init(void)
{
    lock_init(&places_lock);
    lock_init(&own.turn);
    waits_init();
    subscriptions_init();
    part_register(&part);
}
