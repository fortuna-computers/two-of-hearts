/* The interface of all file systems: fs, ramdisk, the FAT code. A Volume is one mounted set of
 * files, such as /sd. Full description: doc/internals/volume.md */
#ifndef VOLUME_H
#define VOLUME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"

typedef enum { FILE_ORDINARY, FILE_FOLDER, FILE_LINK } FileType;

typedef struct {
    FileType type;
    uint64_t size;   /* bytes; 0 for a folder */
    int64_t changed; /* microseconds since 1970, UTC */
    bool executable, read_only;
    uint64_t id; /* equal: the same file. May change on a rename. 0 from folder_next */
} FileInfo;

#define FILE_NAME_SIZE 766 /* 255 characters in UTF-8, and the final zero */

typedef struct {
    char name[8], format[8];
    uint64_t size, free;
    bool read_only;
} VolumeInfo;

typedef struct { /* only what has its set_ field true is changed */
    bool set_changed, set_executable, set_read_only;
    int64_t changed; /* as in FileInfo */
    bool executable, read_only;
} FileChanges;

/* CREATE: if missing. NEW: create, an error if it exists. EMPTY: cut to size 0.
 * The last three need WRITE, or ERROR_BAD_REQUEST. WRITE can read too. */
enum { OPEN_READ = 0, OPEN_WRITE = 1, OPEN_CREATE = 2, OPEN_NEW = 4, OPEN_EMPTY = 8 };

/* ---- The clock ---- */

/* now gives microseconds since 1970, UTC. minutes_east: the time zone, for the dates on cards.
 * Until it is called, what changes gets 2026-01-01. */
void volume_set_clock(int64_t (*now)(void), int minutes_east);

/* For whoever implements a volume: what volume_set_clock got. */
int64_t volume_now(void);
int volume_minutes_east(void);

/* ---- Filled in by whoever implements a volume ----
 * Each of these is the first member of a struct of its own. */

typedef struct Volume Volume;
typedef struct {
    Volume *volume;
} File;
typedef struct {
    Volume *volume;
} Folder;

/* One for each call below. NULL: ERROR_NOT_SUPPORTED. */
typedef struct {
    Error (*open)(Volume *, const char *path, unsigned how, File **);
    Error (*file_read)(File *, uint64_t position, void *to, size_t size, size_t *got);
    Error (*file_write)(File *, uint64_t position, const void *from, size_t size, size_t *written);
    Error (*file_append)(File *, const void *from, size_t size, size_t *written);
    Error (*file_set_size)(File *, uint64_t size);
    Error (*file_flush)(File *);
    Error (*file_info)(File *, FileInfo *);
    Error (*file_close)(File *);

    Error (*info_by_path)(Volume *, const char *path, FileInfo *);
    Error (*change)(Volume *, const char *path, const FileChanges *);
    Error (*create_folder)(Volume *, const char *path);
    Error (*create_link)(Volume *, const char *path, const char *target);
    Error (*read_link)(Volume *, const char *path, char *target, size_t size);
    Error (*remove)(Volume *, const char *path);
    Error (*rename)(Volume *, const char *from, const char *to);

    Error (*open_folder)(Volume *, const char *path, Folder **);
    Error (*folder_next)(Folder *, char name[FILE_NAME_SIZE], FileInfo *);
    void (*folder_close)(Folder *); /* needed if there is open_folder */
    Error (*info)(Volume *, VolumeInfo *);
} VolumeFunctions;

struct Volume {
    const VolumeFunctions *functions;
};

#define VOLUME_CALL(volume, function, arguments) \
    ((volume)->functions->function ? (volume)->functions->function arguments : ERROR_NOT_SUPPORTED)

/* ---- Calls ----
 * Paths: UTF-8, "/" between names, none at the start; "" is the volume's own folder. "." and ".."
 * are ERROR_FILE_BAD_NAME. A link is accepted only as the last name, and only where it says so;
 * anywhere else it is ERROR_FILE_IS_LINK. From threads only. */

static inline Error volume_open(Volume *v, const char *path, unsigned how, File **file)
{
    *file = NULL;
    if (how > (OPEN_WRITE | OPEN_CREATE | OPEN_NEW | OPEN_EMPTY) || (how && !(how & OPEN_WRITE)))
        return ERROR_BAD_REQUEST;
    return VOLUME_CALL(v, open, (v, path, how, file));
}

/* Fewer bytes than asked: the end of the file. */
static inline Error file_read(File *f, uint64_t position, void *to, size_t size, size_t *got)
{
    *got = 0;
    return VOLUME_CALL(f->volume, file_read, (f, position, to, size, got));
}

/* Past the end, the gap is filled with zeros. */
static inline Error file_write(File *f, uint64_t position, const void *from, size_t size,
                               size_t *written)
{
    *written = 0;
    return VOLUME_CALL(f->volume, file_write, (f, position, from, size, written));
}

static inline Error file_append(File *f, const void *from, size_t size, size_t *written)
{
    *written = 0;
    return VOLUME_CALL(f->volume, file_append, (f, from, size, written));
}

static inline Error file_set_size(File *f, uint64_t size)
{
    return VOLUME_CALL(f->volume, file_set_size, (f, size));
}

/* Returns when what was written would survive a power cut. */
static inline Error file_flush(File *f)
{
    return VOLUME_CALL(f->volume, file_flush, (f));
}

static inline Error file_info(File *f, FileInfo *info)
{
    return VOLUME_CALL(f->volume, file_info, (f, info));
}

/* Always closes; the error is of the last save. */
static inline Error file_close(File *f)
{
    return VOLUME_CALL(f->volume, file_close, (f));
}

/* Of a link too. */
static inline Error volume_file_info(Volume *v, const char *path, FileInfo *info)
{
    return VOLUME_CALL(v, info_by_path, (v, path, info));
}

/* Of a link too. */
static inline Error volume_change(Volume *v, const char *path, const FileChanges *changes)
{
    return VOLUME_CALL(v, change, (v, path, changes));
}

static inline Error volume_create_folder(Volume *v, const char *path)
{
    return VOLUME_CALL(v, create_folder, (v, path));
}

static inline Error volume_create_link(Volume *v, const char *path, const char *target)
{
    return VOLUME_CALL(v, create_link, (v, path, target));
}

/* ERROR_BAD_REQUEST if it isn't a link, or if the target and its zero don't fit in size: 1,024
 * is always enough. */
static inline Error volume_read_link(Volume *v, const char *path, char *target, size_t size)
{
    return VOLUME_CALL(v, read_link, (v, path, target, size));
}

/* A file, a link or an empty folder. */
static inline Error volume_remove(Volume *v, const char *path)
{
    return VOLUME_CALL(v, remove, (v, path));
}

/* Of a link too. Replaces what is at `to`. */
static inline Error volume_rename(Volume *v, const char *from, const char *to)
{
    return VOLUME_CALL(v, rename, (v, from, to));
}

static inline Error volume_open_folder(Volume *v, const char *path, Folder **folder)
{
    *folder = NULL;
    return VOLUME_CALL(v, open_folder, (v, path, folder));
}

/* The next thing in the folder, in no order; the name "" at the end. */
static inline Error folder_next(Folder *f, char name[FILE_NAME_SIZE], FileInfo *info)
{
    name[0] = '\0';
    return VOLUME_CALL(f->volume, folder_next, (f, name, info));
}

static inline void folder_close(Folder *f)
{
    f->volume->functions->folder_close(f);
}

static inline Error volume_info(Volume *v, VolumeInfo *info)
{
    return VOLUME_CALL(v, info, (v, info));
}

#endif
