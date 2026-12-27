/* volume.h on FatFs. What FatFs lacks is around each call: real errors, links, ids. */
#include "fs/fat.h"

#include <stdio.h>
#include <string.h>

#include "ff.h"
#include "diskio.h" /* needs the types of ff.h */
#include "fs/fat-date.h"
#include "fs/files.h"
#include "fs/partition.h"
#include "platform.h"

#define MAX_LINK 1023 /* bytes of its target */
#define PART_MAX (1u << 30) /* bytes in one f_read or f_write, which count in 32 bits */
#define FOLDER_ID (1ull << 63)

/* Marks of FIL.flag that ff.c keeps to itself. We need them after an error. */
#define FIL_CHANGED 0x40   /* FA_MODIFIED: f_sync has something to do */
#define FIL_UNWRITTEN 0x80 /* FA_DIRTY: its buffer has what isn't on the card yet */

typedef struct {
    Volume volume;
    Sectors *sectors;
    uint64_t first, count; /* the partition */
    Error disk_error;      /* the last one of this call: FatFs only learns that there was one */
    unsigned drive;        /* FatFs's number: the index in `mounted` */
    unsigned open;         /* files and folders */
    FATFS fatfs;

    /* For one call at a time. Here because threads' stacks are small. */
    FILINFO found;
    FIL probe;
    char target[MAX_LINK + 1];
} FatVolume;

typedef struct {
    File file;
    FIL fil;
    FileInfo info; /* all but the size, which fil has */
} FatFile;

typedef struct {
    Folder folder;
    DIR dir;
    Error failed;    /* FatFs would say that the list ended */
    char fat_path[]; /* as FatFs wants it */
} FatFolder;

static FatVolume *mounted[FF_VOLUMES];

/* ---- What FatFs calls ---- */

static bool is_inside(const FatVolume *v, LBA_t sector, UINT count)
{
    return sector < v->count && count <= v->count - sector;
}

DSTATUS disk_status(BYTE drive)
{
    return mounted[drive]->sectors->read_only ? STA_PROTECT : 0;
}

DSTATUS disk_initialize(BYTE drive)
{
    return disk_status(drive);
}

DRESULT disk_read(BYTE drive, BYTE *to, LBA_t sector, UINT count)
{
    FatVolume *v = mounted[drive];
    Error e = is_inside(v, sector, count) ? v->sectors->read(v->sectors, v->first + sector, count, to)
                                          : ERROR_FILE_DAMAGED;

    if (e != OK)
        v->disk_error = e;
    return e == OK ? RES_OK : RES_ERROR;
}

DRESULT disk_write(BYTE drive, const BYTE *from, LBA_t sector, UINT count)
{
    FatVolume *v = mounted[drive];
    Error e = is_inside(v, sector, count)
                  ? v->sectors->write(v->sectors, v->first + sector, count, from)
                  : ERROR_FILE_DAMAGED;

    if (e != OK)
        v->disk_error = e;
    return e == OK ? RES_OK : RES_ERROR;
}

DRESULT disk_ioctl(BYTE drive, BYTE command, void *argument)
{
    FatVolume *v = mounted[drive];
    Error e;

    (void)argument;
    if (command != CTRL_SYNC)
        return RES_PARERR;
    e = v->sectors->flush(v->sectors);
    if (e != OK)
        v->disk_error = e;
    return e == OK ? RES_OK : RES_ERROR;
}

/* Cards have the local time. */
static uint32_t to_card_date(int64_t time)
{
    int64_t east = volume_minutes_east() * INT64_C(60000000);

    /* So far from any date of a card, the zone changes nothing. */
    if (east > 0 ? time > INT64_MAX - east : time < INT64_MIN - east)
        east = 0;
    return to_fat_date(time + east);
}

static int64_t from_card_date(uint32_t date)
{
    return from_fat_date(date) - volume_minutes_east() * INT64_C(60000000);
}

/* The date of changes. */
DWORD get_fattime(void)
{
    return to_card_date(volume_now());
}

void *ff_memalloc(UINT size)
{
    return mem_alloc(size);
}

void ff_memfree(void *memory)
{
    mem_free(memory);
}

/* ---- Results and paths ---- */

static Error to_error(FatVolume *v, FRESULT result)
{
    Error e = v->disk_error;

    v->disk_error = OK;
    switch (result) {
    case FR_OK: return OK;
    case FR_DISK_ERR: return e != OK ? e : ERROR_FILE_DAMAGED;
    case FR_NO_FILE:
    case FR_NO_PATH: return ERROR_FILE_NOT_FOUND;
    case FR_INVALID_NAME: return ERROR_FILE_BAD_NAME;
    case FR_EXIST: return ERROR_FILE_EXISTS;
    case FR_DENIED:
    case FR_WRITE_PROTECTED: return ERROR_FILE_READ_ONLY;
    case FR_NOT_ENOUGH_CORE: return ERROR_NO_MEMORY;
    case FR_INVALID_OBJECT:
    case FR_INVALID_PARAMETER: return ERROR_BAD_REQUEST;
    default: return ERROR_FILE_DAMAGED;
    }
}

/* When something new gets an entry in a folder, FatFs says "denied" if it doesn't fit. */
static Error to_error_of_new(FatVolume *v, FRESULT result)
{
    Error e = to_error(v, result);

    return result == FR_DENIED ? ERROR_FILE_NO_SPACE : e;
}

/* FatFs reads some paths in its own way: "\" as "/", a control character as the end, and "a." as
 * "a". Those never reach it. */
static Error check_path(const char *path)
{
    const char *name = path;

    if (!*path)
        return OK;
    for (const char *at = path;; at++) {
        if (*at == '/' || !*at) {
            size_t length = (size_t)(at - name);

            if (length == 0 || (length == 1 && name[0] == '.') ||
                (length == 2 && name[0] == '.' && name[1] == '.'))
                return ERROR_FILE_BAD_NAME;
            if (at[-1] == '.' || at[-1] == ' ')
                return ERROR_FILE_NOT_FOUND;
            if (!*at)
                return OK;
            name = at + 1;
        } else if (*at == '\\' || (unsigned char)*at < ' ') {
            return ERROR_FILE_BAD_NAME;
        }
    }
}

static size_t fat_path_size(const char *path)
{
    return strlen(path) + 3;
}

static void write_fat_path(const FatVolume *v, const char *path, char *to)
{
    to[0] = (char)('0' + v->drive);
    to[1] = ':';
    strcpy(to + 2, path);
}

/* Checks a path and gives it as FatFs wants it, with the drive before; free it with mem_free. */
static Error make_fat_path(const FatVolume *v, const char *path, char **fat_path)
{
    Error e = check_path(path);

    if (e != OK)
        return e;
    *fat_path = mem_alloc(fat_path_size(path));
    if (!*fat_path)
        return ERROR_NO_MEMORY;
    write_fat_path(v, path, *fat_path);
    return OK;
}

/* For the path of something new. FatFs refuses the characters that a name can't have, and one that
 * is too long. */
static Error check_new_path(const char *path)
{
    size_t length = strlen(path);

    return length && (path[length - 1] == '.' || path[length - 1] == ' ') ? ERROR_FILE_BAD_NAME
                                                                          : OK;
}

/* ---- Finding ---- */

static uint64_t id_of_file(const FatVolume *v, const FIL *fil)
{
    /* The place of its entry. The 1 makes sure that it is never 0: entries are at even places. */
    if (v->fatfs.fs_type == FS_EXFAT)
        return (uint64_t)fil->obj.c_scl << 32 | fil->obj.c_ofs | 1;
    return (uint64_t)fil->dir_sect * SECTOR_SIZE + (uint64_t)(fil->dir_ptr - v->fatfs.win) + 1;
}

static bool is_target(const char *text, size_t size)
{
    for (size_t i = 0; i < size; i++)
        if ((unsigned char)text[i] < ' ' || text[i] == 0x7f)
            return false;
    return size > 0 && size <= MAX_LINK;
}

/* Is this hidden file a link? Leaves its target in v->target. */
static Error check_link(FatVolume *v, const char *fat_path, bool *is_link)
{
    FRESULT result = f_open(&v->probe, fat_path, FA_READ);
    UINT size = 0;
    Error e;

    *is_link = false;
    if (result == FR_OK)
        result = f_read(&v->probe, v->target, MAX_LINK, &size);
    e = to_error(v, result);
    if (e == ERROR_FILE_DAMAGED || e == ERROR_FILE_BAD_NAME)
        return OK; /* whatever it is, it isn't a link */
    if (e != OK)
        return e;
    v->target[size] = '\0';
    *is_link = is_target(v->target, size);
    return OK;
}

/* From v->found, which FatFs filled in for this path. All but the id. */
static Error fill_info(FatVolume *v, const char *fat_path, FileInfo *info)
{
    const FILINFO *f = &v->found;
    bool is_folder = f->fattrib & AM_DIR;

    *info = (FileInfo){
        .type = is_folder ? FILE_FOLDER : FILE_ORDINARY,
        .size = is_folder ? 0 : f->fsize,
        .changed = from_card_date((uint32_t)f->fdate << 16 | f->ftime),
        .executable = !is_folder && (f->fattrib & AM_SYS),
        .read_only = f->fattrib & AM_RDO,
    };
    if (!is_folder && (f->fattrib & AM_HID) && f->fsize > 0 && f->fsize <= MAX_LINK) {
        bool is_link;
        Error e = check_link(v, fat_path, &is_link);

        if (e != OK)
            return e;
        if (is_link)
            info->type = FILE_LINK;
    }
    return OK;
}

/* Something in the middle of this path isn't a folder: says what. */
static Error explain_no_path(FatVolume *v, char *fat_path)
{
    for (char *slash = fat_path; (slash = strchr(slash, '/')); slash++) {
        FileInfo info;
        Error e;

        *slash = '\0';
        e = to_error(v, f_stat(fat_path, &v->found));
        if (e == OK)
            e = fill_info(v, fat_path, &info);
        *slash = '/';
        if (e != OK)
            return e;
        if (info.type != FILE_FOLDER)
            return info.type == FILE_LINK ? ERROR_FILE_IS_LINK : ERROR_FILE_NOT_FOLDER;
    }
    return ERROR_FILE_NOT_FOUND;
}

/* What is at this path, all but the id. For a link, its target is then in v->target. */
static Error find(FatVolume *v, char *fat_path, FileInfo *info)
{
    FRESULT result;

    if (!fat_path[2]) { /* the main folder, which has no entry anywhere */
        *info = (FileInfo){ .type = FILE_FOLDER, .changed = from_card_date(0) };
        return OK;
    }
    result = f_stat(fat_path, &v->found);
    if (result == FR_NO_PATH)
        return explain_no_path(v, fat_path);
    return result == FR_OK ? fill_info(v, fat_path, info) : to_error(v, result);
}

static Error find_id(FatVolume *v, const char *fat_path, FileInfo *info)
{
    FRESULT result;

    if (info->type == FILE_FOLDER) {
        DIR dir;

        result = f_opendir(&dir, fat_path);
        if (result == FR_OK)
            info->id = FOLDER_ID | dir.obj.sclust;
    } else {
        result = f_open(&v->probe, fat_path, FA_READ);
        if (result == FR_OK)
            info->id = id_of_file(v, &v->probe);
    }
    return to_error(v, result);
}

static Error find_with_id(FatVolume *v, char *fat_path, FileInfo *info)
{
    Error e = find(v, fat_path, info);

    return e == OK ? find_id(v, fat_path, info) : e;
}

/* For something new: OK if there is nothing at this path. Then free *fat_path with mem_free. */
static Error find_free(FatVolume *v, const char *path, char **fat_path)
{
    FileInfo info;
    Error e = check_new_path(path);

    if (e == OK)
        e = make_fat_path(v, path, fat_path);
    if (e != OK)
        return e;
    e = find(v, *fat_path, &info);
    if (e == ERROR_FILE_NOT_FOUND)
        return OK;
    mem_free(*fat_path);
    return e == OK ? ERROR_FILE_EXISTS : e;
}

/* ---- volume.h: by path ---- */

static Error info_by_path(Volume *volume, const char *path, FileInfo *info)
{
    FatVolume *v = (FatVolume *)volume;
    char *fat_path;
    Error e = make_fat_path(v, path, &fat_path);

    if (e != OK)
        return e;
    e = find_with_id(v, fat_path, info);
    mem_free(fat_path);
    return e;
}

static Error read_link(Volume *volume, const char *path, char *target, size_t size)
{
    FatVolume *v = (FatVolume *)volume;
    FileInfo info;
    char *fat_path;
    Error e = make_fat_path(v, path, &fat_path);

    if (e != OK)
        return e;
    e = find(v, fat_path, &info);
    mem_free(fat_path);
    if (e != OK)
        return e;
    if (info.type != FILE_LINK || info.size >= size)
        return ERROR_BAD_REQUEST;
    memcpy(target, v->target, (size_t)info.size + 1);
    return OK;
}

static Error change(Volume *volume, const char *path, const FileChanges *changes)
{
    FatVolume *v = (FatVolume *)volume;
    BYTE marks = (changes->executable ? AM_SYS : 0) | (changes->read_only ? AM_RDO : 0);
    BYTE which = (changes->set_executable ? AM_SYS : 0) | (changes->set_read_only ? AM_RDO : 0);
    FileInfo info;
    char *fat_path;
    Error e;

    if (!*path)
        return ERROR_BAD_REQUEST;
    e = make_fat_path(v, path, &fat_path);
    if (e != OK)
        return e;
    e = find(v, fat_path, &info);
    if (e == OK && info.type == FILE_FOLDER && changes->set_executable)
        e = ERROR_NOT_SUPPORTED;
    if (e == OK && which)
        e = to_error(v, f_chmod(fat_path, marks, which));
    if (e == OK && changes->set_changed) {
        uint32_t date = to_card_date(changes->changed);

        v->found.fdate = (WORD)(date >> 16);
        v->found.ftime = (WORD)date;
        e = to_error(v, f_utime(fat_path, &v->found));
    }
    mem_free(fat_path);
    return e;
}

static Error create_folder(Volume *volume, const char *path)
{
    FatVolume *v = (FatVolume *)volume;
    char *fat_path;
    DWORD free = UINT32_MAX;
    FATFS *fatfs;
    Error e = find_free(v, path, &fat_path);

    if (e != OK)
        return e;
    /* When the folder above has to grow and can't, on exFAT f_mkdir gives back the new one's
     * cluster with an FFOBJID that it never filled in, and may free those of other files. So
     * there must be enough for both: the entry of a name takes at most 2 clusters. */
    if (v->fatfs.fs_type == FS_EXFAT)
        e = to_error(v, f_getfree(fat_path, &free, &fatfs));
    if (e == OK)
        e = free < 3 ? ERROR_FILE_NO_SPACE : to_error_of_new(v, f_mkdir(fat_path));
    if (e == OK && strcmp(path, REMOVED_FOLDER) == 0)
        e = to_error(v, f_chmod(fat_path, AM_HID, AM_HID));
    mem_free(fat_path);
    return e;
}

static Error create_link(Volume *volume, const char *path, const char *target)
{
    FatVolume *v = (FatVolume *)volume;
    size_t size = strlen(target);
    UINT written = 0;
    char *fat_path;
    Error e, close_error;

    if (!is_target(target, size))
        return ERROR_BAD_REQUEST;
    e = find_free(v, path, &fat_path);
    if (e != OK)
        return e;
    e = to_error_of_new(v, f_open(&v->probe, fat_path, FA_WRITE | FA_CREATE_NEW));
    if (e == OK) {
        e = to_error(v, f_write(&v->probe, target, (UINT)size, &written));
        if (e == OK && written < size)
            e = ERROR_FILE_NO_SPACE;
        close_error = to_error(v, f_close(&v->probe));
        if (e == OK)
            e = close_error;
        if (e == OK)
            e = to_error(v, f_chmod(fat_path, AM_HID, AM_HID));
        if (e != OK)
            to_error(v, f_unlink(fat_path)); /* the first error is the one that counts */
    }
    mem_free(fat_path);
    return e;
}

/* info: of what is there. */
static Error remove_found(FatVolume *v, const char *fat_path, const FileInfo *info)
{
    FRESULT result;
    Error e;

    if (info->read_only)
        return ERROR_FILE_READ_ONLY;
    result = f_unlink(fat_path);
    e = to_error(v, result);
    return result == FR_DENIED ? ERROR_FILE_NOT_EMPTY : e;
}

static Error remove_path(Volume *volume, const char *path)
{
    FatVolume *v = (FatVolume *)volume;
    FileInfo info;
    char *fat_path;
    Error e;

    if (!*path)
        return ERROR_BAD_REQUEST;
    e = make_fat_path(v, path, &fat_path);
    if (e != OK)
        return e;
    e = find(v, fat_path, &info);
    if (e == OK)
        e = remove_found(v, fat_path, &info);
    mem_free(fat_path);
    return e;
}

/* ERROR_BAD_REQUEST if one of the folders above fat_path is the one with this id: a folder moved
 * into itself would be lost, and FatFs doesn't notice. */
static Error check_not_inside(FatVolume *v, char *fat_path, uint64_t id)
{
    for (char *slash = fat_path; (slash = strchr(slash, '/')); slash++) {
        FileInfo info;
        Error e;

        *slash = '\0';
        e = find_with_id(v, fat_path, &info);
        *slash = '/';
        if (e != OK)
            return e;
        if (info.id == id)
            return ERROR_BAD_REQUEST;
    }
    return OK;
}

/* Removes what is at `to`, if `from` may replace it. */
static Error make_room(FatVolume *v, const char *to_path, const FileInfo *from, const FileInfo *to)
{
    if (from->type == FILE_FOLDER && to->type != FILE_FOLDER)
        return ERROR_FILE_NOT_FOLDER;
    if (from->type != FILE_FOLDER && to->type == FILE_FOLDER)
        return ERROR_FILE_IS_FOLDER;
    return remove_found(v, to_path, to);
}

/* Removes a file's second name, but not its content, which is of the first. */
static void remove_second_name(FatVolume *v, const char *fat_path)
{
    FIL *f = &v->probe;
    FRESULT result = f_open(f, fat_path, FA_WRITE);

    if (result == FR_OK) {
        f->obj.sclust = 0;
        f->obj.objsize = 0;
        f->obj.stat = 0;
        f->flag |= FIL_CHANGED;
        result = f_close(f);
    }
    if (result == FR_OK)
        result = f_unlink(fat_path);
    to_error(v, result); /* the error of the rename is the one that counts */
}

/* FatFs writes the new name and then removes the old one. When one of these writes fails it may
 * have both, or only the new one: undoes it, or ends it. A folder with both stays so. */
static Error settle_rename(FatVolume *v, const char *from_path, const char *to_path, Error e)
{
    FRESULT from = f_stat(from_path, &v->found), to = f_stat(to_path, &v->found);

    to_error(v, FR_OK); /* forgets the errors of these two */
    if (to != FR_OK)
        return e;
    if (from == FR_NO_FILE)
        return to_error(v, f_chmod(to_path, 0, 0)); /* changes nothing, but writes what is left */
    if (from == FR_OK && !(v->found.fattrib & AM_DIR))
        remove_second_name(v, to_path);
    return e;
}

static Error rename_found(FatVolume *v, char *from_path, char *to_path)
{
    FileInfo from, to;
    FRESULT result;
    bool is_same;
    Error e = find_with_id(v, from_path, &from);

    if (e == OK && from.type == FILE_FOLDER)
        e = check_not_inside(v, to_path, from.id);
    if (e != OK)
        return e;
    if (strcmp(from_path, to_path) == 0) /* FatFs would replace a long name with this short one */
        return v->sectors->read_only ? ERROR_FILE_READ_ONLY : OK;
    e = find_with_id(v, to_path, &to);
    is_same = e == OK && to.id == from.id; /* only other capitals */
    if (e == OK && !is_same)
        e = make_room(v, to_path, &from, &to);
    if (e != OK && e != ERROR_FILE_NOT_FOUND)
        return e;
    result = f_rename(from_path, to_path);
    e = to_error_of_new(v, result);
    return result == FR_DISK_ERR && !is_same ? settle_rename(v, from_path, to_path, e) : e;
}

static Error rename_path(Volume *volume, const char *from, const char *to)
{
    FatVolume *v = (FatVolume *)volume;
    char *from_path, *to_path;
    Error e;

    if (!*from || !*to)
        return ERROR_BAD_REQUEST;
    e = check_new_path(to);
    if (e == OK)
        e = make_fat_path(v, from, &from_path);
    if (e != OK)
        return e;
    e = make_fat_path(v, to, &to_path);
    if (e == OK) {
        e = rename_found(v, from_path, to_path);
        mem_free(to_path);
    }
    mem_free(from_path);
    return e;
}

static Error get_info(Volume *volume, VolumeInfo *info)
{
    static const char *const formats[] = {
        [FS_FAT12] = "FAT12", [FS_FAT16] = "FAT16", [FS_FAT32] = "FAT32", [FS_EXFAT] = "exFAT"
    };
    FatVolume *v = (FatVolume *)volume;
    char path[3];
    DWORD free;
    FATFS *fatfs;
    uint64_t cluster = (uint64_t)v->fatfs.csize * SECTOR_SIZE;
    Error e;

    write_fat_path(v, "", path);
    e = to_error(v, f_getfree(path, &free, &fatfs));
    if (e != OK)
        return e;
    *info = (VolumeInfo){
        .size = (v->fatfs.n_fatent - 2) * cluster,
        .free = free * cluster,
        .read_only = v->sectors->read_only,
    };
    strcpy(info->format, formats[v->fatfs.fs_type]);
    return OK;
}

/* ---- volume.h: files ---- */

/* FatFs refuses a file after any error, but the next call may work. */
static void forget_error(FIL *fil)
{
    fil->err = 0;
    fil->fptr = 0;
    if (!(fil->flag & FIL_UNWRITTEN))
        fil->sect = 0; /* the failed call may have spoiled the buffer */
}

/* After a call that changes the file. What it did before an error has to be saved too. */
static Error end_change(FatVolume *v, FatFile *f, FRESULT result)
{
    f->info.changed = from_card_date(get_fattime());
    f->fil.flag |= FIL_CHANGED;
    if (result != FR_OK)
        forget_error(&f->fil);
    return to_error(v, result);
}

/* May bytes up to `end` be written? */
static Error check_write(const FatVolume *v, const FatFile *f, uint64_t end)
{
    if (!(f->fil.flag & FA_WRITE))
        return ERROR_FILE_READ_ONLY;
    if (v->fatfs.fs_type != FS_EXFAT && end > UINT32_MAX)
        return ERROR_FILE_TOO_BIG;
    if (f_size(&f->fil) && f->fil.obj.sclust == 0)
        return ERROR_FILE_DAMAGED;
    return OK;
}

/* From a position that isn't past the end. */
static Error write_bytes(FatVolume *v, FatFile *f, uint64_t position, const void *from, size_t size,
                         size_t *written)
{
    while (*written < size) {
        size_t left = size - *written;
        UINT part = left < PART_MAX ? (UINT)left : PART_MAX, done = 0;
        FRESULT result = f_lseek(&f->fil, position + *written);
        Error e;

        if (result == FR_OK)
            result = f_write(&f->fil, (const char *)from + *written, part, &done);
        *written += done;
        e = end_change(v, f, result);
        if (e != OK)
            return e;
        if (done != part)
            return ERROR_FILE_NO_SPACE;
    }
    return OK;
}

static Error cut(FatVolume *v, FatFile *f, uint64_t size)
{
    FRESULT result = f_lseek(&f->fil, size);

    if (result == FR_OK)
        result = f_truncate(&f->fil);
    return end_change(v, f, result);
}

/* With zeros: FatFs would leave what was on the card. All of it, or nothing. */
static Error grow(FatVolume *v, FatFile *f, uint64_t size)
{
    static const uint8_t zeros[8 * SECTOR_SIZE];
    uint64_t old = f_size(&f->fil), at = old;
    Error e = OK;

    if ((size - old) / SECTOR_SIZE > v->count) /* don't fill the whole card to find out */
        return ERROR_FILE_NO_SPACE;
    while (e == OK && at < size) {
        size_t part = sizeof zeros - at % SECTOR_SIZE, written = 0;

        if (part > size - at)
            part = (size_t)(size - at);
        e = write_bytes(v, f, at, zeros, part, &written);
        at += written;
    }
    if (e != OK)
        cut(v, f, old); /* the first error is the one that counts */
    return e;
}

/* The file of `find`, or a new one if `is_new`. */
static Error open_found(FatVolume *v, FatFile *f, const char *fat_path, unsigned how, bool is_new)
{
    BYTE mode = how & OPEN_WRITE ? FA_READ | FA_WRITE : FA_READ;
    Error e;

    if (is_new) {
        e = to_error_of_new(v, f_open(&f->fil, fat_path, mode | FA_CREATE_NEW));
        f->info = (FileInfo){ .type = FILE_ORDINARY, .changed = from_card_date(get_fattime()) };
    } else {
        e = to_error(v, f_open(&f->fil, fat_path, mode));
        /* Not by FatFs's FA_CREATE_ALWAYS, which clears the marks. */
        if (e == OK && (how & OPEN_EMPTY)) {
            e = cut(v, f, 0);
            if (e != OK)
                to_error(v, f_close(&f->fil));
        }
    }
    if (e == OK)
        f->info.id = id_of_file(v, &f->fil);
    return e;
}

static Error open_file(Volume *volume, const char *path, unsigned how, File **file)
{
    FatVolume *v = (FatVolume *)volume;
    bool is_new = false;
    FatFile *f;
    char *fat_path;
    Error e = how & (OPEN_CREATE | OPEN_NEW) ? check_new_path(path) : OK;

    if (e == OK)
        e = make_fat_path(v, path, &fat_path);
    if (e != OK)
        return e;
    f = mem_alloc(sizeof *f);
    if (!f) {
        mem_free(fat_path);
        return ERROR_NO_MEMORY;
    }
    e = find(v, fat_path, &f->info);
    if (e == ERROR_FILE_NOT_FOUND && (how & (OPEN_CREATE | OPEN_NEW))) {
        is_new = true;
        e = OK;
    } else if (e == OK && (how & OPEN_NEW)) {
        e = ERROR_FILE_EXISTS;
    } else if (e == OK && f->info.type != FILE_ORDINARY) {
        e = f->info.type == FILE_LINK ? ERROR_FILE_IS_LINK : ERROR_FILE_IS_FOLDER;
    }
    if (e == OK)
        e = open_found(v, f, fat_path, how, is_new);
    mem_free(fat_path);
    if (e != OK) {
        mem_free(f);
        return e;
    }
    f->file.volume = volume;
    v->open++;
    *file = &f->file;
    return OK;
}

static Error read_file(File *file, uint64_t position, void *to, size_t size, size_t *got)
{
    FatVolume *v = (FatVolume *)file->volume;
    FatFile *f = (FatFile *)file;
    FIL *fil = &f->fil;
    uint64_t file_size = f_size(fil);

    if (position >= file_size)
        return OK;
    if (size > file_size - position)
        size = (size_t)(file_size - position);
    if (fil->obj.sclust == 0) /* f_lseek would give it a cluster, writing on the card */
        return ERROR_FILE_DAMAGED;
    while (*got < size) {
        size_t left = size - *got;
        UINT part = left < PART_MAX ? (UINT)left : PART_MAX, done = 0;
        FRESULT result = f_lseek(fil, position + *got);

        if (result == FR_OK)
            result = f_read(fil, (char *)to + *got, part, &done);
        *got += done;
        if (result != FR_OK) {
            forget_error(fil);
            return to_error(v, result);
        }
        if (done != part)
            return ERROR_FILE_DAMAGED;
    }
    return OK;
}

static Error write_file(File *file, uint64_t position, const void *from, size_t size,
                        size_t *written)
{
    FatVolume *v = (FatVolume *)file->volume;
    FatFile *f = (FatFile *)file;
    Error e = check_write(v, f, position > UINT64_MAX - size ? UINT64_MAX : position + size);

    if (e == OK && position > UINT64_MAX - size)
        e = ERROR_FILE_TOO_BIG;
    if (e == OK && size && position > f_size(&f->fil))
        e = grow(v, f, position);
    return e == OK ? write_bytes(v, f, position, from, size, written) : e;
}

static Error append_to_file(File *file, const void *from, size_t size, size_t *written)
{
    return write_file(file, f_size(&((FatFile *)file)->fil), from, size, written);
}

static Error set_file_size(File *file, uint64_t size)
{
    FatVolume *v = (FatVolume *)file->volume;
    FatFile *f = (FatFile *)file;
    uint64_t old = f_size(&f->fil);
    Error e = check_write(v, f, size);

    if (e != OK || size == old)
        return e;
    return size > old ? grow(v, f, size) : cut(v, f, size);
}

/* Also tells FatFs again that there is something to save, which it forgets after some errors. */
static Error save(FatVolume *v, FatFile *f)
{
    FRESULT result = f_sync(&f->fil);

    if (result != FR_OK)
        f->fil.flag |= FIL_CHANGED;
    return to_error(v, result);
}

static Error flush_file(File *file)
{
    FatVolume *v = (FatVolume *)file->volume;
    Error e = save(v, (FatFile *)file);

    return e == OK ? v->sectors->flush(v->sectors) : e;
}

static Error info_of_file(File *file, FileInfo *info)
{
    *info = ((FatFile *)file)->info;
    info->size = f_size(&((FatFile *)file)->fil);
    return OK;
}

static Error close_file(File *file)
{
    FatVolume *v = (FatVolume *)file->volume;
    Error e = to_error(v, f_close(&((FatFile *)file)->fil));

    v->open--;
    mem_free(file);
    return e;
}

/* ---- volume.h: folders ---- */

static Error open_folder(Volume *volume, const char *path, Folder **folder)
{
    FatVolume *v = (FatVolume *)volume;
    FatFolder *f;
    FileInfo info;
    Error e = check_path(path);

    if (e != OK)
        return e;
    f = mem_alloc(sizeof *f + fat_path_size(path));
    if (!f)
        return ERROR_NO_MEMORY;
    write_fat_path(v, path, f->fat_path);
    e = find(v, f->fat_path, &info);
    if (e == OK && info.type != FILE_FOLDER)
        e = info.type == FILE_LINK ? ERROR_FILE_IS_LINK : ERROR_FILE_NOT_FOLDER;
    if (e == OK)
        e = to_error(v, f_opendir(&f->dir, f->fat_path));
    if (e != OK) {
        mem_free(f);
        return e;
    }
    f->folder.volume = volume;
    f->failed = OK;
    v->open++;
    *folder = &f->folder;
    return OK;
}

static Error next_in_folder(Folder *folder, char name[FILE_NAME_SIZE], FileInfo *info)
{
    FatVolume *v = (FatVolume *)folder->volume;
    FatFolder *f = (FatFolder *)folder;
    size_t folder_size, name_size;
    char *fat_path;
    Error e;

    if (f->failed != OK)
        return f->failed;
    f->failed = to_error(v, f_readdir(&f->dir, &v->found));
    if (f->failed != OK || !v->found.fname[0])
        return f->failed;

    /* Its path is needed only to see whether it is a link. */
    folder_size = strlen(f->fat_path);
    name_size = strlen(v->found.fname) + 1;
    fat_path = mem_alloc(folder_size + 1 + name_size);
    if (!fat_path)
        return f->failed = ERROR_NO_MEMORY;
    memcpy(fat_path, f->fat_path, folder_size);
    fat_path[folder_size] = '/';
    memcpy(fat_path + folder_size + 1, v->found.fname, name_size);
    e = fill_info(v, fat_path, info);
    mem_free(fat_path);
    if (e != OK)
        return f->failed = e;
    memcpy(name, v->found.fname, name_size);
    return OK;
}

static void close_folder(Folder *folder)
{
    FatVolume *v = (FatVolume *)folder->volume;

    f_closedir(&((FatFolder *)folder)->dir);
    v->open--;
    mem_free(folder);
}

/* ---- Mounting ---- */

static const VolumeFunctions functions = {
    .open = open_file,
    .file_read = read_file,
    .file_write = write_file,
    .file_append = append_to_file,
    .file_set_size = set_file_size,
    .file_flush = flush_file,
    .file_info = info_of_file,
    .file_close = close_file,
    .info_by_path = info_by_path,
    .change = change,
    .create_folder = create_folder,
    .create_link = create_link,
    .read_link = read_link,
    .remove = remove_path,
    .rename = rename_path,
    .open_folder = open_folder,
    .folder_next = next_in_folder,
    .folder_close = close_folder,
    .info = get_info,
};

Error fat_mount(Sectors *sectors, Volume **volume)
{
    Partition partition;
    FatVolume *v;
    unsigned drive = 0;
    char path[3];
    Error e;

    *volume = NULL;
    while (drive < FF_VOLUMES && mounted[drive])
        drive++;
    if (drive == FF_VOLUMES)
        return ERROR_BAD_REQUEST;
    e = partition_find(sectors, &partition);
    if (e != OK)
        return e;
    v = mem_alloc(sizeof *v);
    if (!v)
        return ERROR_NO_MEMORY;
    memset(v, 0, sizeof *v);
    v->volume.functions = &functions;
    v->sectors = sectors;
    v->first = partition.first;
    v->count = partition.count;
    v->drive = drive;
    mounted[drive] = v;
    write_fat_path(v, "", path);
    e = to_error(v, f_mount(&v->fatfs, path, 1));
    if (e != OK) {
        fat_unmount(&v->volume);
        return e;
    }
    *volume = &v->volume;
    return OK;
}

Error fat_unmount(Volume *volume)
{
    FatVolume *v = (FatVolume *)volume;
    char path[3];

    if (v->open)
        return ERROR_FILE_OPEN;
    write_fat_path(v, "", path);
    f_mount(NULL, path, 0);
    mounted[v->drive] = NULL;
    mem_free(v);
    return OK;
}
