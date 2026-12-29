#include "names.h"

#include <stdio.h>
#include <string.h>

#include "clock.h"
#include "platform.h"
#include "resolver/db-key.h"
#include "resolver/folder.h"
#include "resolver/named.h"

#define MOST_NAMES 16 /* of one program */

typedef struct RegisteredName RegisteredName;
struct RegisteredName {
    Resource link; /* first */
    RegisteredName *next;
    int number; /* the program's */
    int64_t since;
    bool open, gone; /* gone: not on the list, and freed when it is closed */
    char text[REGISTERED_SIZE];
};

/* A folder is there while some name is inside it. This is only for one that is open. */
typedef struct NameFolder NameFolder;
struct NameFolder {
    Resource resource; /* first */
    NameFolder *next;
    char path[REGISTERED_SIZE];
};

static Lock names_lock; /* covers both lists and what changes in them */
static RegisteredName *registered;
static NameFolder *open_folders;

void process_names_init(void)
{
    lock_init(&names_lock);
}

/* ---- Parts of a name ---- */

/* What comes after the folder in a name, or NULL if the name isn't inside it. */
static const char *rest_in(const char *folder, const char *name)
{
    size_t length = strlen(folder);

    if (length == 0)
        return name;
    return strncmp(name, folder, length) == 0 && name[length] == '/' ? name + length + 1 : NULL;
}

/* As strcmp, of the first part of rest. */
static int compare_part(const char *rest, const char *part)
{
    size_t length = strcspn(rest, "/");
    int order = strncmp(rest, part, length);

    return order == 0 && part[length] ? -1 : order;
}

/* The numbers in /proc are of the programs themselves. */
static bool is_number(const char *part, size_t length)
{
    return strspn(part, "0123456789") >= length;
}

static bool is_right(const char *name)
{
    if (strlen(name) >= REGISTERED_SIZE || is_number(name, strcspn(name, "/")))
        return false;
    for (;;) {
        size_t length = strcspn(name, "/");

        if (!named_is_name(name, length))
            return false;
        if (!name[length])
            return true;
        name += length + 1;
    }
}

/* ---- Registering ---- */

/* With the lock. */
static Error check_free(int number, const char *name)
{
    int count = 0;

    for (const RegisteredName *r = registered; r; r = r->next) {
        if (strcmp(r->text, name) == 0 || rest_in(r->text, name) || rest_in(name, r->text))
            return ERROR_FILE_EXISTS;
        count += r->number == number;
    }
    return count < MOST_NAMES ? OK : ERROR_NO_MEMORY;
}

static Error read_target(Resource *resource, char *path, size_t size)
{
    int length = snprintf(path, size, "/proc/%d", ((RegisteredName *)resource)->number);

    return (size_t)length < size ? OK : ERROR_BAD_REQUEST;
}

static void close_link(Resource *resource)
{
    RegisteredName *r = (RegisteredName *)resource;

    lock(&names_lock);
    r->open = false;
    bool last = r->gone;
    unlock(&names_lock);
    if (last)
        mem_free(r);
}

Error process_names_add(int number, const char *name)
{
    if (!is_right(name))
        return ERROR_FILE_BAD_NAME;
    RegisteredName *r = mem_alloc(sizeof *r);
    if (!r)
        return ERROR_NO_MEMORY;
    *r = (RegisteredName){
        .link = { .type = RESOURCE_LINK, .target = read_target, .close = close_link },
        .number = number, .since = clock_now(),
    };
    strcpy(r->text, name);

    lock(&names_lock);
    Error e = check_free(number, name);
    if (e == OK) {
        r->next = registered;
        registered = r;
    }
    unlock(&names_lock);
    if (e != OK)
        mem_free(r);
    return e;
}

void process_names_end(int number)
{
    RegisteredName **link = &registered;

    lock(&names_lock);
    while (*link) {
        RegisteredName *r = *link;

        if (r->number != number) {
            link = &r->next;
            continue;
        }
        *link = r->next;
        r->gone = true;
        if (!r->open)
            mem_free(r);
    }
    unlock(&names_lock);
}

/* ---- Looking ---- */

/* With the lock. */
static bool look(const char *folder, const char *part, NameEntry *entry)
{
    bool found = false;

    *entry = (NameEntry){ .details.type = RESOURCE_LINK };
    for (const RegisteredName *r = registered; r; r = r->next) {
        const char *rest = rest_in(folder, r->text);

        if (!rest || compare_part(rest, part) != 0)
            continue;
        if (rest[strlen(part)])
            entry->details.type = RESOURCE_FOLDER;
        else
            snprintf(entry->target, sizeof entry->target, "/proc/%d", r->number);
        if (!found || r->since > entry->details.changed) /* a folder: when the last name came */
            entry->details.changed = r->since;
        found = true;
    }
    return found;
}

bool process_names_look(const char *folder, const char *part, NameEntry *entry)
{
    lock(&names_lock);
    bool found = look(folder, part, entry);
    unlock(&names_lock);
    return found;
}

/* The one that follows `part` in alphabetical order, which it replaces; the first one follows "". */
static bool next_part(const char *folder, char part[REGISTERED_SIZE], NameEntry *entry)
{
    char next[REGISTERED_SIZE] = "";

    lock(&names_lock);
    for (const RegisteredName *r = registered; r; r = r->next) {
        const char *rest = rest_in(folder, r->text);

        if (rest && compare_part(rest, part) > 0 && (!*next || compare_part(rest, next) < 0))
            snprintf(next, sizeof next, "%.*s", (int)strcspn(rest, "/"), rest);
    }
    if (*next)
        look(folder, strcpy(part, next), entry);
    unlock(&names_lock);
    return *next;
}

/* One at a time: names_add runs without the lock. */
Error process_names_list(const char *folder, Names *names)
{
    char part[REGISTERED_SIZE] = "";
    NameEntry entry;
    Error e = OK;

    while (e == OK && next_part(folder, part, &entry))
        e = names_add(names, part, &entry.details);
    return e;
}

Error process_names_split(const char *key, char part[REGISTERED_SIZE], const char **field)
{
    if (db_key_next(&key, part, REGISTERED_SIZE) != OK)
        return ERROR_NOT_FOUND; /* it is too long, for one */
    *field = key ? key : "";
    return key && (!*key || strchr(key, '/')) ? ERROR_NOT_FOUND : OK;
}

/* ---- A folder of names ---- */

static const char *path_of(Resource *resource)
{
    return ((NameFolder *)resource)->path;
}

/* Somebody may register a name there again, and then it goes on. */
static bool is_gone(Resource *resource)
{
    char part[REGISTERED_SIZE] = "";
    NameEntry entry;

    return !next_part(path_of(resource), part, &entry);
}

static Error look_at_key(Resource *resource, const char *key, const char **field, NameEntry *entry)
{
    char part[REGISTERED_SIZE];
    Error e = process_names_split(key, part, field);

    if (is_gone(resource))
        return ERROR_GONE;
    if (e == OK && !process_names_look(path_of(resource), part, entry))
        e = ERROR_NOT_FOUND;
    return e;
}

static Error list_folder(Resource *resource, const char *inside, Names *names)
{
    const char *field;
    NameEntry entry;

    if (!*inside)
        return is_gone(resource) ? ERROR_GONE : process_names_list(path_of(resource), names);
    Error e = look_at_key(resource, inside, &field, &entry);
    if (e != OK)
        return e;
    return *field ? ERROR_NOT_FOUND : folder_list_fields(&entry.details, names);
}

static Error get_in_folder(Resource *resource, const char *key, DbValue *value)
{
    const char *field;
    NameEntry entry;
    Error e = look_at_key(resource, key, &field, &entry);

    return e == OK ? folder_get(&entry.details, *entry.target ? entry.target : NULL, field, value)
                   : e;
}

/* Names only go away with their program. */
static Error update_folder(Resource *resource, const DbChange *changes)
{
    const char *field;
    NameEntry entry;

    for (const DbChange *c = changes; c->action; c++) {
        if (c->action != DB_REMOVE || strchr(c->key, '/'))
            return ERROR_NOT_SUPPORTED;
        Error e = look_at_key(resource, c->key, &field, &entry);
        if (e != OK)
            return e == ERROR_NOT_FOUND ? ERROR_FILE_NOT_FOUND : e;
    }
    return ERROR_FILE_READ_ONLY;
}

static Error get_details(Resource *resource, Details *details)
{
    char path[REGISTERED_SIZE];
    NameEntry entry;

    strcpy(path, path_of(resource));
    char *last = strrchr(path, '/');
    if (last)
        *last = '\0';
    process_names_look(last ? path : "", last ? last + 1 : path, &entry);
    *details = (Details){ .type = RESOURCE_FOLDER, .changed = entry.details.changed };
    return OK;
}

static void close_folder(Resource *resource)
{
    NameFolder **link = &open_folders;

    lock(&names_lock);
    while (&(*link)->resource != resource)
        link = &(*link)->next;
    *link = (*link)->next;
    unlock(&names_lock);
    mem_free(resource);
}

/* ---- Opening ---- */

/* With the lock. The same one if it is open already. */
static Error use_folder(const char *path, Resource **resource)
{
    static const Resource functions = { .type = RESOURCE_FOLDER, .list = list_folder,
                                        .get = get_in_folder, .update = update_folder,
                                        .details = get_details, .close = close_folder };
    NameFolder *f = open_folders;

    while (f && strcmp(f->path, path) != 0)
        f = f->next;
    if (!f) {
        f = mem_alloc(sizeof *f);
        if (!f)
            return ERROR_NO_MEMORY;
        *f = (NameFolder){ .resource = functions, .next = open_folders };
        strcpy(f->path, path); /* it fits: a longer name is inside it */
        open_folders = f;
    }
    *resource = &f->resource;
    return OK;
}

/* With the lock. */
static Error open_name(const char *inside, unsigned how, Resource **resource)
{
    for (RegisteredName *r = registered; r; r = r->next) {
        bool is_link = strcmp(r->text, inside) == 0;

        if (rest_in(r->text, inside))
            return ERROR_FILE_IS_LINK;
        if (!is_link && !rest_in(inside, r->text))
            continue;
        if (how & OPEN_NEW)
            return ERROR_FILE_EXISTS;
        if (!is_link)
            return use_folder(inside, resource);
        r->open = true;
        *resource = &r->link;
        return OK;
    }
    return ERROR_FILE_NOT_FOUND;
}

Error process_names_open(const char *inside, unsigned how, Resource **resource)
{
    lock(&names_lock);
    Error e = open_name(inside, how, resource);
    unlock(&names_lock);
    return e;
}
