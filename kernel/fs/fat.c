/* volume.h on FatFs. What FatFs lacks is around each call: real errors, links, ids. */
#include "fs/fat.h"

#include <stdio.h>
#include <string.h>

#include "ff.h"
#include "diskio.h" /* needs the types of ff.h */
#include "fs/partition.h"
#include "platform.h"

#define MAX_LINK 1023 /* bytes of its target */
#define READ_MAX (1u << 30) /* bytes in one f_read, which counts in 32 bits */
#define FOLDER_ID (1ull << 63)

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
    FileInfo info; /* when it was opened */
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

/* The date of changes. 2026-01-01 until there is a clock (7.1c). */
DWORD get_fattime(void)
{
    return (DWORD)(2026 - 1980) << 25 | 1u << 21 | 1u << 16;
}

void *ff_memalloc(UINT size)
{
    return mem_alloc(size);
}

void ff_memfree(void *memory)
{
    mem_free(memory);
}

/* ---- Results, dates, paths ---- */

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

/* On the card: local time, for now UTC. A day or month 0, as in a date never set, counts as 1. */
static int64_t from_fat_date(WORD date, WORD time)
{
    static const uint16_t days_before[] = { 0,   31,  59,  90,  120, 151,
                                            181, 212, 243, 273, 304, 334 };
    unsigned years = date >> 9, month = date >> 5 & 15, day = date & 31;
    unsigned days;

    month = month < 1 ? 1 : month > 12 ? 12 : month;
    day = day < 1 ? 1 : day;
    /* 1980 is a leap year; 2100 isn't. */
    days = 3652 + years * 365 + (years + 3) / 4 - (years > 120) + days_before[month - 1] + day - 1;
    if (month > 2 && years % 4 == 0 && years != 120)
        days++;
    return (days * INT64_C(86400) + (time >> 11) * 3600 + (time >> 5 & 63) * 60 + (time & 31) * 2) *
           1000000;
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

/* ---- Finding ---- */

static uint64_t id_of_file(const FatVolume *v, const FIL *fil)
{
    /* The place of its entry. The 1 makes sure that it is never 0: entries are at even places. */
    if (v->fatfs.fs_type == FS_EXFAT)
        return (uint64_t)fil->obj.c_scl << 32 | fil->obj.c_ofs | 1;
    return (uint64_t)fil->dir_sect * SECTOR_SIZE + (uint64_t)(fil->dir_ptr - v->fatfs.win) + 1;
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
    for (UINT i = 0; i < size; i++)
        if ((unsigned char)v->target[i] < ' ' || v->target[i] == 0x7f)
            return OK;
    *is_link = size > 0;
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
        .changed = from_fat_date(f->fdate, f->ftime),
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
        *info = (FileInfo){ .type = FILE_FOLDER, .changed = from_fat_date(0, 0) };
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

/* ---- volume.h: by path ---- */

static Error info_by_path(Volume *volume, const char *path, FileInfo *info)
{
    FatVolume *v = (FatVolume *)volume;
    char *fat_path;
    Error e = make_fat_path(v, path, &fat_path);

    if (e != OK)
        return e;
    e = find(v, fat_path, info);
    if (e == OK)
        e = find_id(v, fat_path, info);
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

static Error open_file(Volume *volume, const char *path, unsigned how, File **file)
{
    FatVolume *v = (FatVolume *)volume;
    FatFile *f;
    FileInfo info;
    char *fat_path;
    Error e;

    if (how != OPEN_READ)
        return ERROR_NOT_SUPPORTED; /* until 7.1b */
    e = make_fat_path(v, path, &fat_path);
    if (e != OK)
        return e;
    e = find(v, fat_path, &info);
    if (e == OK && info.type != FILE_ORDINARY)
        e = info.type == FILE_LINK ? ERROR_FILE_IS_LINK : ERROR_FILE_IS_FOLDER;
    f = e == OK ? mem_alloc(sizeof *f) : NULL;
    if (e == OK && !f)
        e = ERROR_NO_MEMORY;
    if (e == OK)
        e = to_error(v, f_open(&f->fil, fat_path, FA_READ));
    mem_free(fat_path);
    if (e != OK) {
        mem_free(f);
        return e;
    }
    f->file.volume = volume;
    f->info = info;
    f->info.id = id_of_file(v, &f->fil);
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
        UINT part = left < READ_MAX ? (UINT)left : READ_MAX, done = 0;
        FRESULT result = f_lseek(fil, position + *got);

        if (result == FR_OK)
            result = f_read(fil, (char *)to + *got, part, &done);
        *got += done;
        if (result != FR_OK) {
            /* FatFs would refuse this file from now on, but the next read may work. */
            fil->err = 0;
            fil->fptr = 0;
            fil->sect = 0;
            return to_error(v, result);
        }
        if (done != part)
            return ERROR_FILE_DAMAGED;
    }
    return OK;
}

static Error info_of_file(File *file, FileInfo *info)
{
    *info = ((FatFile *)file)->info;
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
    .file_info = info_of_file,
    .file_close = close_file,
    .info_by_path = info_by_path,
    .read_link = read_link,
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
