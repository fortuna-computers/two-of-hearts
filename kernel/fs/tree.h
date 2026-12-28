/* Only inside fs: the files of one card, whoever keeps them, the FAT code or the emulator's folder of
 * the PC. Full description: doc/internals/tree.md */
#ifndef TREE_H
#define TREE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"
#include "resolver/folder.h"

typedef enum { FILE_ORDINARY, FILE_FOLDER, FILE_LINK } FileType;

typedef struct {
    FileType type;
    uint64_t size;   /* bytes; 0 for a folder */
    int64_t changed; /* microseconds since 1970, UTC */
    bool executable, read_only;
    uint64_t id; /* equal: the same file. May change on a rename. 0 from folder_next */
} FileInfo;

typedef struct {
    char format[8];
    uint64_t size, free;
    bool read_only;
} TreeInfo;

typedef struct { /* only what has its set_ field true is changed */
    bool set_changed, set_executable, set_read_only;
    int64_t changed; /* as in FileInfo */
    bool executable, read_only;
} FileChanges;

/* ---- Filled in by whoever implements a tree ----
 * Each of these is the first member of a struct of its own. */

typedef struct FileTree FileTree;
typedef struct {
    FileTree *tree;
} File;
typedef struct {
    FileTree *tree;
} Folder;

/* One for each call below. NULL: ERROR_NOT_SUPPORTED. */
typedef struct {
    Error (*open)(FileTree *, const char *path, unsigned how, File **);
    Error (*file_read)(File *, uint64_t position, void *to, size_t size, size_t *got);
    Error (*file_write)(File *, uint64_t position, const void *from, size_t size, size_t *written);
    Error (*file_set_size)(File *, uint64_t size);
    Error (*file_replace)(File *, const void *from, size_t size);
    Error (*file_flush)(File *);
    Error (*file_info)(File *, FileInfo *);
    Error (*file_close)(File *);

    Error (*info_by_path)(FileTree *, const char *path, FileInfo *);
    Error (*real_name)(FileTree *, const char *path, char name[NAME_SIZE]);
    Error (*change)(FileTree *, const char *path, const FileChanges *);
    Error (*create_folder)(FileTree *, const char *path);
    Error (*create_link)(FileTree *, const char *path, const char *target);
    Error (*read_link)(FileTree *, const char *path, char *target, size_t size);
    Error (*remove)(FileTree *, const char *path);
    Error (*rename)(FileTree *, const char *from, const char *to);

    Error (*open_folder)(FileTree *, const char *path, Folder **);
    Error (*folder_next)(Folder *, char name[NAME_SIZE], FileInfo *);
    void (*folder_close)(Folder *); /* needed if there is open_folder */
    Error (*info)(FileTree *, TreeInfo *);
} TreeFunctions;

struct FileTree {
    const TreeFunctions *functions;
};

#define TREE_CALL(tree, function, arguments) \
    ((tree)->functions->function ? (tree)->functions->function arguments : ERROR_NOT_SUPPORTED)

/* ---- Calls ----
 * Paths: UTF-8, "/" between names, none at the start; "" is the tree's own folder. "." and ".."
 * are ERROR_FILE_BAD_NAME. A link is accepted only as the last name, and only where it says so;
 * anywhere else it is ERROR_FILE_IS_LINK. From threads only. */

static inline Error tree_open(FileTree *v, const char *path, unsigned how, File **file)
{
    *file = NULL;
    if (how > (OPEN_WRITE | OPEN_CREATE | OPEN_NEW | OPEN_EMPTY) || (how && !(how & OPEN_WRITE)))
        return ERROR_BAD_REQUEST;
    return TREE_CALL(v, open, (v, path, how, file));
}

/* Fewer bytes than asked: the end of the file. */
static inline Error file_read(File *f, uint64_t position, void *to, size_t size, size_t *got)
{
    *got = 0;
    return TREE_CALL(f->tree, file_read, (f, position, to, size, got));
}

/* Past the end, the gap is filled with zeros. */
static inline Error file_write(File *f, uint64_t position, const void *from, size_t size,
                               size_t *written)
{
    *written = 0;
    return TREE_CALL(f->tree, file_write, (f, position, from, size, written));
}

static inline Error file_set_size(File *f, uint64_t size)
{
    return TREE_CALL(f->tree, file_set_size, (f, size));
}

/* All its contents, or nothing, also after a power cut. On the disk when it returns. */
static inline Error file_replace(File *f, const void *from, size_t size)
{
    return TREE_CALL(f->tree, file_replace, (f, from, size));
}

/* Returns when what was written would survive a power cut. */
static inline Error file_flush(File *f)
{
    return TREE_CALL(f->tree, file_flush, (f));
}

static inline Error file_info(File *f, FileInfo *info)
{
    return TREE_CALL(f->tree, file_info, (f, info));
}

/* Always closes; the error is of the last save. */
static inline Error file_close(File *f)
{
    return TREE_CALL(f->tree, file_close, (f));
}

/* Of a link too. */
static inline Error tree_file_info(FileTree *v, const char *path, FileInfo *info)
{
    return TREE_CALL(v, info_by_path, (v, path, info));
}

/* Of a file: the last name of the path, as the folder has it. A card finds it with other capitals
 * too. */
static inline Error tree_real_name(FileTree *v, const char *path, char name[NAME_SIZE])
{
    return TREE_CALL(v, real_name, (v, path, name));
}

/* Of a link too. */
static inline Error tree_change(FileTree *v, const char *path, const FileChanges *changes)
{
    return TREE_CALL(v, change, (v, path, changes));
}

static inline Error tree_create_folder(FileTree *v, const char *path)
{
    return TREE_CALL(v, create_folder, (v, path));
}

static inline Error tree_create_link(FileTree *v, const char *path, const char *target)
{
    return TREE_CALL(v, create_link, (v, path, target));
}

/* ERROR_BAD_REQUEST if it isn't a link, or if the target and its zero don't fit in size: 1,024
 * is always enough. */
static inline Error tree_read_link(FileTree *v, const char *path, char *target, size_t size)
{
    return TREE_CALL(v, read_link, (v, path, target, size));
}

/* A file, a link or an empty folder. */
static inline Error tree_remove(FileTree *v, const char *path)
{
    return TREE_CALL(v, remove, (v, path));
}

/* Of a link too. Replaces what is at `to`. */
static inline Error tree_rename(FileTree *v, const char *from, const char *to)
{
    return TREE_CALL(v, rename, (v, from, to));
}

static inline Error tree_open_folder(FileTree *v, const char *path, Folder **folder)
{
    *folder = NULL;
    return TREE_CALL(v, open_folder, (v, path, folder));
}

/* The next thing in the folder, in no order; the name "" at the end. */
static inline Error folder_next(Folder *f, char name[NAME_SIZE], FileInfo *info)
{
    name[0] = '\0';
    return TREE_CALL(f->tree, folder_next, (f, name, info));
}

static inline void folder_close(Folder *f)
{
    f->tree->functions->folder_close(f);
}

static inline Error tree_info(FileTree *v, TreeInfo *info)
{
    return TREE_CALL(v, info, (v, info));
}

#endif
