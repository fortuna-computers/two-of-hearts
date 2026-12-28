/* The files that a module gives the resolver, such as those of /tmp, as a FileTree, so that they pass
 * the tests of tree.h. Each call goes through the functions of the resources.
 * What programs will ask of the resolver itself (7.5) is done here: who opened only to read can't
 * write. */
#ifndef RESOURCE_FILES_H
#define RESOURCE_FILES_H

#include <stdlib.h>

#include "resolver/folder.h"
#include "resolver/places.h"
#include "file-tests.h"

typedef struct {
    FileTree tree;
    const char *root;       /* such as "/tmp" */
    uint64_t (*free)(void); /* or NULL: it is read-only */
    Error (*info)(FileTree *, TreeInfo *); /* or NULL: from free */
} ResourceFiles;

typedef struct {
    File file;
    OpenResource *open;
    bool may_write;
    char path[];
} ResourceFile;

typedef struct ListedName ListedName;
struct ListedName {
    ListedName *next;
    FileInfo info;
    char name[];
};

typedef struct {
    Names names; /* first: list gives it back */
    ListedName *first, **last;
} NameList;

typedef struct {
    Folder folder;
    OpenResource *open;
    bool listed; /* only once the first name is asked for */
    NameList list;
} ResourceFolder;

static inline FileType resource_file_type(ResourceType type)
{
    return type == RESOURCE_FOLDER ? FILE_FOLDER : type == RESOURCE_LINK ? FILE_LINK
                                                                         : FILE_ORDINARY;
}

/* Without following links, and with its functions ready to be called. */
static inline Error resource_begin(FileTree *v, const char *path, size_t length, unsigned how,
                                   OpenResource **open, Resource **resource)
{
    const char *root = ((ResourceFiles *)v)->root;
    size_t root_length = strlen(root), from;
    char *full = malloc(root_length + length + 2);

    memcpy(full, root, root_length);
    full[root_length] = length ? '/' : '\0';
    memcpy(full + root_length + 1, path, length);
    full[root_length + 1 + length] = '\0';
    Error e = places_open(full, how, open, &from);
    free(full);
    if (e == ERROR_FILE_NOT_FOUND && from == 0)
        e = ERROR_GONE; /* the whole card */
    if (e != OK)
        return e;
    e = resolver_begin(*open, resource);
    if (e != OK)
        resolver_close(*open);
    return e;
}

static inline void resource_end(OpenResource *open)
{
    resolver_end(open);
    resolver_close(open);
}

/* The folder that the path is in. *key is the path's last name, as a key; to free. */
static inline Error resource_begin_folder(FileTree *v, const char *path, OpenResource **open,
                                          Resource **folder, char **key)
{
    const char *slash = strrchr(path, '/'), *name = slash ? slash + 1 : path;

    if (*path == '/' || !*name || strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
        return ERROR_FILE_BAD_NAME; /* the resolver never gives a module such a path */
    Error e = resource_begin(v, path, slash ? (size_t)(slash - path) : 0, OPEN_READ, open, folder);

    if (e != OK)
        return e;
    if ((*folder)->type != RESOURCE_FOLDER) {
        e = (*folder)->type == RESOURCE_LINK ? ERROR_FILE_IS_LINK : ERROR_FILE_NOT_FOLDER;
        resource_end(*open);
        return e;
    }
    char *to = *key = malloc(2 * strlen(name) + 1);
    for (; *name; name++) {
        *to++ = *name;
        if (*name == '~')
            *to++ = '0';
    }
    *to = '\0';
    return OK;
}

static inline Error resource_get(Resource *folder, const char *name, const char *field,
                                 DbValue *value)
{
    char *key = malloc(strlen(name) + strlen(field) + 2);

    sprintf(key, "%s/%s", name, field);
    Error e = folder->get(folder, key, value);
    free(key);
    return e == ERROR_NOT_FOUND ? ERROR_FILE_NOT_FOUND : e;
}

static inline Error resource_info_by_path(FileTree *v, const char *path, FileInfo *info)
{
    OpenResource *open, *folder_open;
    Resource *resource, *folder;
    char *name, date[DATE_SIZE];
    DbValue value = { .text = date, .text_size = sizeof date };
    Error e = resource_begin(v, path, strlen(path), OPEN_READ, &open, &resource);

    if (e != OK)
        return e;
    *info = (FileInfo){ .type = resource_file_type(resource->type), .id = (uintptr_t)resource };
    if (*path && (e = resource_begin_folder(v, path, &folder_open, &folder, &name)) == OK) {
        e = resource_get(folder, name, "date", &value);
        CHECK(e != OK || folder_date_from_text(date, &info->changed));
        if (e == OK && (e = resource_get(folder, name, "read_only", &value)) == OK)
            info->read_only = value.boolean;
        if (e == OK && resource->type == RESOURCE_FILE) {
            CHECK(resource_get(folder, name, "size", &value) == OK);
            info->size = (uint64_t)value.integer;
            CHECK(resource_get(folder, name, "executable", &value) == OK);
            info->executable = value.boolean;
        } else if (e == OK && resource->type == RESOURCE_LINK) {
            char *target = malloc(TARGET_SIZE);

            CHECK(resource->target(resource, target, TARGET_SIZE) == OK);
            info->size = strlen(target);
            free(target);
        }
        free(name);
        resource_end(folder_open);
    }
    resource_end(open);
    return e;
}

/* These files make a difference between capitals. */
static inline Error resource_real_name(FileTree *v, const char *path, char name[NAME_SIZE])
{
    const char *slash = strrchr(path, '/');

    strcpy(name, slash ? slash + 1 : path);
    return *path ? tree_file_info(v, path, &(FileInfo){ 0 }) : ERROR_BAD_REQUEST;
}

/* ---- Files ---- */

static inline Error resource_open_file(FileTree *v, const char *path, unsigned how, File **file)
{
    OpenResource *open;
    Resource *resource;
    Error e = resource_begin(v, path, strlen(path), how, &open, &resource);

    if (e != OK)
        return e;
    if (resource->type != RESOURCE_FILE) {
        e = resource->type == RESOURCE_LINK ? ERROR_FILE_IS_LINK : ERROR_FILE_IS_FOLDER;
        resource_end(open);
        return e;
    }
    resolver_end(open);
    ResourceFile *f = malloc(sizeof *f + strlen(path) + 1);
    *f = (ResourceFile){ .file.tree = v, .open = open, .may_write = how & OPEN_WRITE };
    strcpy(f->path, path);
    *file = &f->file;
    return OK;
}

static inline Error resource_close_file(File *file)
{
    ResourceFile *f = (ResourceFile *)file;
    Resource *resource;
    Error e = resolver_begin(f->open, &resource);

    if (e == OK) {
        if (f->may_write && resource->flush)
            e = resource->flush(resource);
        resolver_end(f->open);
    }
    resolver_close(f->open);
    free(f);
    return e;
}

static inline Error resource_read(File *file, uint64_t position, void *to, size_t size, size_t *got)
{
    ResourceFile *f = (ResourceFile *)file;
    Resource *resource;
    Error e = resolver_begin(f->open, &resource);

    if (e == OK) {
        e = resource->read_at(resource, position, to, size, got);
        resolver_end(f->open);
    }
    return e;
}

static inline Error resource_begin_write(ResourceFile *f, Resource **resource)
{
    return f->may_write ? resolver_begin(f->open, resource) : ERROR_FILE_READ_ONLY;
}

static inline Error resource_write(File *file, uint64_t position, const void *from, size_t size,
                                   size_t *written)
{
    ResourceFile *f = (ResourceFile *)file;
    Resource *resource;
    Error e = resource_begin_write(f, &resource);

    if (e == OK) {
        e = resource->write_at(resource, position, from, size, written);
        resolver_end(f->open);
    }
    return e;
}

static inline Error resource_set_size(File *file, uint64_t size)
{
    ResourceFile *f = (ResourceFile *)file;
    Resource *resource;
    Error e = resource_begin_write(f, &resource);

    if (e == OK) {
        e = resource->resize(resource, size);
        resolver_end(f->open);
    }
    return e;
}

static inline Error resource_replace(File *file, const void *from, size_t size)
{
    ResourceFile *f = (ResourceFile *)file;
    Resource *resource;
    Error e = resource_begin_write(f, &resource);

    if (e == OK) {
        e = resource->replace ? resource->replace(resource, from, size) : ERROR_FILE_READ_ONLY;
        resolver_end(f->open);
    }
    return e;
}

static inline Error resource_flush(File *file)
{
    ResourceFile *f = (ResourceFile *)file;
    Resource *resource;
    Error e = resolver_begin(f->open, &resource);

    if (e == OK) {
        if (resource->flush)
            e = resource->flush(resource);
        resolver_end(f->open);
    }
    return e;
}

/* If it isn't at its path any more, only the type, the size and the id. */
static inline Error resource_info_of_file(File *file, FileInfo *info)
{
    ResourceFile *f = (ResourceFile *)file;
    FileInfo by_path;
    Resource *resource;
    Error e = resolver_begin(f->open, &resource);

    if (e != OK)
        return e;
    *info = (FileInfo){ .type = FILE_ORDINARY, .id = (uintptr_t)resource };
    e = resource->size(resource, &info->size);
    if (e == OK && resource_info_by_path(file->tree, f->path, &by_path) == OK &&
        by_path.id == info->id) {
        by_path.size = info->size;
        *info = by_path;
    }
    resolver_end(f->open);
    return e;
}

/* ---- Folders ---- */

static inline Error resource_add_name(Names *names, const char *name, const Details *details)
{
    NameList *list = (NameList *)names;
    ListedName *n = malloc(sizeof *n + strlen(name) + 1);

    *n = (ListedName){ .info = { .type = resource_file_type(details->type), .size = details->size,
                                 .changed = details->changed, .executable = details->executable,
                                 .read_only = details->read_only } };
    strcpy(n->name, name);
    *list->last = n;
    list->last = &n->next;
    return OK;
}

static inline Error resource_open_folder(FileTree *v, const char *path, Folder **folder)
{
    OpenResource *open;
    Resource *resource;
    Error e = resource_begin(v, path, strlen(path), OPEN_READ, &open, &resource);

    if (e != OK)
        return e;
    if (resource->type != RESOURCE_FOLDER) {
        e = resource->type == RESOURCE_LINK ? ERROR_FILE_IS_LINK : ERROR_FILE_NOT_FOLDER;
        resource_end(open);
        return e;
    }
    ResourceFolder *f = malloc(sizeof *f);
    *f = (ResourceFolder){ .folder.tree = v, .open = open, .list.names.add = resource_add_name };
    f->list.last = &f->list.first;
    *folder = &f->folder;
    resolver_end(open);
    return OK;
}

/* The names as they were when the first was asked for. */
static inline Error resource_next(Folder *folder, char name[NAME_SIZE], FileInfo *info)
{
    ResourceFolder *f = (ResourceFolder *)folder;
    Resource *resource;
    Error e = resolver_begin(f->open, &resource);

    if (e != OK)
        return e;
    if (!f->listed)
        e = resource->list(resource, "", &f->list.names);
    f->listed = true;
    resolver_end(f->open);
    ListedName *n = f->list.first;
    if (e == OK && n) {
        strcpy(name, n->name);
        *info = n->info;
        f->list.first = n->next;
        free(n);
    }
    return e;
}

static inline void resource_close_folder(Folder *folder)
{
    ResourceFolder *f = (ResourceFolder *)folder;

    while (f->list.first) {
        ListedName *next = f->list.first->next;

        free(f->list.first);
        f->list.first = next;
    }
    resolver_close(f->open);
    free(f);
}

/* ---- Changes ---- */

/* `changes`, whose keys are what comes after the name, or NULL; at most 3. */
static inline Error resource_update(FileTree *v, const char *path, const DbChange *changes)
{
    DbChange full[4] = { 0 };
    OpenResource *open;
    Resource *folder;
    char *name;

    if (!*path)
        return ERROR_BAD_REQUEST;
    Error e = resource_begin_folder(v, path, &open, &folder, &name);
    if (e != OK)
        return e;
    for (int i = 0; changes[i].action; i++) {
        const char *field = changes[i].key ? changes[i].key : "";
        char *key = malloc(strlen(name) + strlen(field) + 2);

        sprintf(key, "%s%s%s", name, *field ? "/" : "", field);
        full[i] = changes[i];
        full[i].key = key;
    }
    e = folder->update ? folder->update(folder, full) : ERROR_FILE_READ_ONLY;
    for (int i = 0; full[i].action; i++)
        free((char *)full[i].key);
    free(name);
    resource_end(open);
    return e;
}

static inline DbValue resource_text(const char *text)
{
    return (DbValue){ .type = DB_TEXT, .text = (char *)text };
}

static inline Error resource_change(FileTree *v, const char *path, const FileChanges *changes)
{
    DbChange list[4] = { 0 };
    char date[DATE_SIZE];
    int count = 0;

    folder_date_to_text(changes->changed, date);
    if (changes->set_changed)
        list[count++] = (DbChange){ DB_SET, "date", .value = resource_text(date) };
    if (changes->set_executable)
        list[count++] = (DbChange){ DB_SET, "executable",
                                    .value = { DB_BOOL, .boolean = changes->executable } };
    if (changes->set_read_only)
        list[count++] = (DbChange){ DB_SET, "read_only",
                                    .value = { DB_BOOL, .boolean = changes->read_only } };
    return resource_update(v, path, list);
}

static inline Error resource_create_folder(FileTree *v, const char *path)
{
    if (!*path)
        return ERROR_FILE_EXISTS;
    return resource_update(v, path, (DbChange[]){
        { DB_SET, .value = { DB_OBJECT } },
        { DB_SET, "type", .value = resource_text("folder") },
        { 0 },
    });
}

static inline Error resource_create_link(FileTree *v, const char *path, const char *target)
{
    if (!*path)
        return ERROR_FILE_EXISTS;
    return resource_update(v, path, (DbChange[]){
        { DB_SET, .value = { DB_OBJECT } },
        { DB_SET, "type", .value = resource_text("link") },
        { DB_SET, "to", .value = resource_text(target) },
        { 0 },
    });
}

static inline Error resource_read_link(FileTree *v, const char *path, char *target, size_t size)
{
    OpenResource *open;
    Resource *resource;
    Error e = resource_begin(v, path, strlen(path), OPEN_READ, &open, &resource);

    if (e != OK)
        return e;
    e = resource->type == RESOURCE_LINK ? resource->target(resource, target, size)
                                        : ERROR_BAD_REQUEST;
    resource_end(open);
    return e;
}

static inline Error resource_remove(FileTree *v, const char *path)
{
    return resource_update(v, path, (DbChange[]){ { .action = DB_REMOVE }, { 0 } });
}

static inline Error resource_rename(FileTree *v, const char *from, const char *to)
{
    OpenResource *open;
    Resource *folder;
    char *name;

    if (!*from || !*to)
        return ERROR_BAD_REQUEST;
    Error e = resource_begin_folder(v, to, &open, &folder, &name);
    if (e != OK)
        return e;
    e = resource_update(v, from, (DbChange[]){
        { DB_MOVE, .to = folder, .new_key = name, .replace = true },
        { 0 },
    });
    free(name);
    resource_end(open);
    return e;
}

static inline Error resource_volume_info(FileTree *v, TreeInfo *info)
{
    ResourceFiles *files = (ResourceFiles *)v;

    if (files->info)
        return files->info(v, info);
    *info = (TreeInfo){ .read_only = !files->free };
    if (files->free) {
        info->free = files->free();
        info->size = info->free + 1024 * 1024; /* only certainly more than fits */
    }
    return OK;
}

static const TreeFunctions resource_functions = {
    .open = resource_open_file,
    .file_read = resource_read,
    .file_write = resource_write,
    .file_set_size = resource_set_size,
    .file_replace = resource_replace,
    .file_flush = resource_flush,
    .file_info = resource_info_of_file,
    .file_close = resource_close_file,
    .info_by_path = resource_info_by_path,
    .real_name = resource_real_name,
    .change = resource_change,
    .create_folder = resource_create_folder,
    .create_link = resource_create_link,
    .read_link = resource_read_link,
    .remove = resource_remove,
    .rename = resource_rename,
    .open_folder = resource_open_folder,
    .folder_next = resource_next,
    .folder_close = resource_close_folder,
    .info = resource_volume_info,
};

/* free: how many bytes still fit; NULL if it is read-only. */
static inline FileTree *resource_files(ResourceFiles *files, const char *root, uint64_t (*free)(void))
{
    *files = (ResourceFiles){ .tree.functions = &resource_functions, .root = root, .free = free };
    return &files->tree;
}

/* ---- The name of an open file, which a FileTree doesn't tell ---- */

static inline Error resource_name(File *file, char name[NAME_SIZE])
{
    ResourceFile *f = (ResourceFile *)file;
    Resource *resource;
    Error e = resolver_begin(f->open, &resource);

    if (e == OK) {
        e = resource->name(resource, name);
        resolver_end(f->open);
    }
    return e;
}

static inline bool resource_is_named(File *file, const char *expected)
{
    char *name = malloc(NAME_SIZE);
    bool is = resource_name(file, name) == OK && strcmp(name, expected) == 0;

    free(name);
    return is;
}

/* For files that can be renamed. */
static inline void resource_test_name(FileTree *v)
{
    char *name = malloc(NAME_SIZE);
    File *file, *other;

    CHECK(tree_create_folder(v, "named") == OK);
    tree_put(v, "named/First name.txt", "1");
    tree_put(v, "named/replaced", "2");
    CHECK(tree_open(v, "named/First name.txt", OPEN_WRITE, &file) == OK);
    CHECK(tree_open(v, "named/replaced", OPEN_READ, &other) == OK);
    CHECK(resource_is_named(file, "First name.txt") && resource_is_named(other, "replaced"));
    CHECK(tree_rename(v, "named/First name.txt", "named/ação") == OK);
    CHECK(resource_is_named(file, "ação"));
    CHECK(tree_rename(v, "named", "named again") == OK && resource_is_named(file, "ação"));
    CHECK(file_replace(file, "new", 3) == OK && resource_is_named(file, "ação"));
    CHECK(tree_rename(v, "named again/ação", "named again/replaced") == OK);
    CHECK(resource_is_named(file, "replaced") && resource_name(other, name) == ERROR_NOT_FOUND);
    CHECK(tree_rename(v, "named again/replaced", "in the main folder") == OK);
    CHECK(resource_is_named(file, "in the main folder"));
    CHECK(tree_remove(v, "in the main folder") == OK);
    tree_put(v, "in the main folder", "another");
    CHECK(resource_name(file, name) == ERROR_NOT_FOUND);
    CHECK(file_close(file) == OK && file_close(other) == OK);
    CHECK(tree_remove(v, "in the main folder") == OK && tree_remove(v, "named again") == OK);
    free(name);
}

#endif
