/* tree.h on FatFs. What FatFs lacks is around each call: real errors, links, ids. */
#include "fs/fat.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "clock.h"
#include "ff.h"
#include "diskio.h" /* needs the types of ff.h */
#include "fs/fat-date.h"
#include "fs/files.h"
#include "fs/partition.h"
#include "log.h"
#include "platform.h"

#define MAX_LINK 1023 /* bytes of its target */
#define PART_MAX (1u << 30) /* bytes in one f_read or f_write, which count in 32 bits */
#define FOLDER_ID (1ull << 63)

/* Marks of FIL.flag that ff.c keeps to itself. We need them after an error. */
#define FIL_CHANGED 0x40   /* FA_MODIFIED: f_sync has something to do */
#define FIL_UNWRITTEN 0x80 /* FA_DIRTY: its buffer has what isn't on the card yet */

typedef struct {
    FileTree tree;
    Sectors *sectors;
    uint64_t first, count; /* the partition */
    Error disk_error;      /* the last one of this call: FatFs only learns that there was one */
    unsigned drive;        /* FatFs's number: the index in `mounted` */
    unsigned open;         /* files and folders */
    FATFS fatfs;

    bool unsaved;      /* something was written since the last fat_finish */
    bool unflushed;    /* the same, since the last flush */
    bool marked;       /* the card has the "not finished" mark */
    bool needs_repair; /* the mark has to stay */
    LBA_t mark_sector; /* 0-based, as FatFs counts; its copy is `fatfs.fsize` later */
    unsigned mark_byte;
    BYTE mark_bit;     /* 0: this format has no mark */
    bool mark_is_zero; /* the bit is 0 while the card isn't finished */

    /* The last sector of the table that FatFs wrote, not on the card yet: see disk_write. */
    bool has_table, table_has_copy;
    LBA_t table_sector;
    BYTE table[SECTOR_SIZE];
    BYTE marking[SECTOR_SIZE]; /* a sector on its way to the card, with the right mark */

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

static Error read_card(FatVolume *v, LBA_t sector, UINT count, void *to)
{
    return is_inside(v, sector, count) ? v->sectors->read(v->sectors, v->first + sector, count, to)
                                       : ERROR_FILE_DAMAGED;
}

static Error flush_card(FatVolume *v)
{
    Error e = v->unflushed ? v->sectors->flush(v->sectors) : OK;

    if (e == OK)
        v->unflushed = false;
    return e;
}

/* ---- The "not finished" mark, a bit of the card. FatFs knows nothing of it, and may write an old
 * copy of its sector at any time ---- */

static bool has_mark(const FatVolume *v, LBA_t sector)
{
    bool has_copy = v->fatfs.fs_type != FS_EXFAT && v->fatfs.n_fats == 2;

    return v->mark_bit &&
           (sector == v->mark_sector || (has_copy && sector == v->mark_sector + v->fatfs.fsize));
}

/* Writes with the mark as it must be now. */
static Error write_marked(FatVolume *v, LBA_t sector, UINT count, const BYTE *from)
{
    if (!is_inside(v, sector, count))
        return ERROR_FILE_DAMAGED;
    if (count == 1 && has_mark(v, sector)) {
        memmove(v->marking, from, SECTOR_SIZE);
        if (v->marked != v->mark_is_zero)
            v->marking[v->mark_byte] |= v->mark_bit;
        else
            v->marking[v->mark_byte] &= (BYTE)~v->mark_bit;
        from = v->marking;
    }
    v->unflushed = true; /* also after an error: some of it may be written */
    return v->sectors->write(v->sectors, v->first + sector, count, from);
}

/* Returns when it is on the card, so that nothing else comes before it. */
static Error set_mark(FatVolume *v, bool on)
{
    Error e = OK;

    if (v->marked == on)
        return OK;
    if (!v->mark_bit) {
        v->marked = on;
        return OK;
    }
    v->marked = on;
    for (LBA_t sector = v->mark_sector; e == OK && has_mark(v, sector); sector += v->fatfs.fsize) {
        e = read_card(v, sector, 1, v->marking);
        if (e == OK)
            e = write_marked(v, sector, 1, v->marking);
        if (v->fatfs.fs_type == FS_EXFAT)
            break;
    }
    if (e == OK)
        e = flush_card(v);
    if (e != OK) /* on or off, the next try writes it again */
        v->marked = !on;
    return e;
}

/* At mounting. */
static Error find_mark(FatVolume *v)
{
    bool is_exfat = v->fatfs.fs_type == FS_EXFAT;

    if (v->fatfs.fs_type == FS_FAT12)
        return OK;
    v->mark_sector = is_exfat ? v->fatfs.volbase : v->fatfs.fatbase;
    v->mark_byte = is_exfat ? 106 : v->fatfs.fs_type == FS_FAT32 ? 7 : 3;
    v->mark_bit = is_exfat ? 0x02 : v->fatfs.fs_type == FS_FAT32 ? 0x08 : 0x80;
    v->mark_is_zero = !is_exfat;
    Error e = read_card(v, v->mark_sector, 1, v->marking);
    if (e == OK)
        v->marked = v->needs_repair =
            !(v->marking[v->mark_byte] & v->mark_bit) == v->mark_is_zero;
    return e;
}

/* ---- The order of writes. Whenever the power goes, the card may only have used space that belongs
 * to nobody, never a file with what is another's. FatFs mostly writes in such an order, but the
 * disk may change it until the next flush. So each sector with entries or the table waits for a
 * flush of all before it.
 * One thing FatFs does in the wrong order: a folder that grows gets its new cluster before that is
 * emptied. So the last sector of the table waits here until the next sector of that kind, or the
 * next flush. What a file contains may overtake it: its entry is written later ---- */

static Error write_card(FatVolume *v, LBA_t sector, UINT count, const BYTE *from)
{
    Error e = set_mark(v, true);

    if (e != OK)
        return e;
    v->unsaved = true;
    return write_marked(v, sector, count, from);
}

/* After all that was written before. */
static Error write_table(FatVolume *v)
{
    Error e;

    if (!v->has_table)
        return OK;
    e = flush_card(v);
    if (e == OK)
        e = write_card(v, v->table_sector, 1, v->table);
    if (e == OK && v->table_has_copy)
        e = write_card(v, v->table_sector + v->fatfs.fsize, 1, v->table);
    if (e == OK)
        v->has_table = false;
    return e;
}

static Error write_ordered(FatVolume *v, LBA_t sector, const BYTE *from)
{
    bool is_table = sector - v->fatfs.fatbase < v->fatfs.fsize;
    Error e = is_table && v->has_table && v->table_sector == sector ? OK : write_table(v);

    if (e != OK)
        return e;
    if (is_table) {
        memcpy(v->table, from, SECTOR_SIZE);
        v->table_sector = sector;
        v->has_table = v->unsaved = true;
        v->table_has_copy = v->fatfs.n_fats == 2;
        return OK;
    }
    e = flush_card(v);
    return e == OK ? write_card(v, sector, 1, from) : e;
}

/* What FatFs changed and still has in its window too. */
static Error write_all(FatVolume *v)
{
    Error e = OK;

    if (v->fatfs.wflag) {
        e = write_ordered(v, v->fatfs.winsect, v->fatfs.win);
        if (e == OK)
            v->fatfs.wflag = 0;
    }
    if (e == OK)
        e = write_table(v);
    return e == OK ? flush_card(v) : e;
}

static DRESULT to_result(FatVolume *v, Error e)
{
    if (e != OK)
        v->disk_error = e;
    return e == OK ? RES_OK : RES_ERROR;
}

DRESULT disk_read(BYTE drive, BYTE *to, LBA_t sector, UINT count)
{
    FatVolume *v = mounted[drive];

    if (v->has_table && count == 1 && sector == v->table_sector) {
        memcpy(to, v->table, SECTOR_SIZE);
        return RES_OK;
    }
    return to_result(v, read_card(v, sector, count, to));
}

DRESULT disk_write(BYTE drive, const BYTE *from, LBA_t sector, UINT count)
{
    FatVolume *v = mounted[drive];

    if (from == v->fatfs.win) {
        /* FatFs's copy of the table, which it writes right after the first. write_table does it. */
        if (v->fatfs.n_fats == 2 &&
            sector - v->fatfs.fatbase - v->fatfs.fsize < v->fatfs.fsize)
            return RES_OK;
        if (v->fatfs.wflag) /* not so when it empties a cluster, nor for its summary */
            return to_result(v, write_ordered(v, sector, from));
    }
    return to_result(v, write_card(v, sector, count, from));
}

DRESULT disk_ioctl(BYTE drive, BYTE command, void *argument)
{
    FatVolume *v = mounted[drive];
    Error e;

    (void)argument;
    if (command != CTRL_SYNC)
        return RES_PARERR;
    e = write_table(v);
    return to_result(v, e == OK ? flush_card(v) : e);
}

/* Cards have the local time. */
static uint32_t to_card_date(int64_t time)
{
    int64_t east = clock_minutes_east() * INT64_C(60000000);

    /* So far from any date of a card, the zone changes nothing. */
    if (east > 0 ? time > INT64_MAX - east : time < INT64_MIN - east)
        east = 0;
    return to_fat_date(time + east);
}

static int64_t from_card_date(uint32_t date)
{
    return from_fat_date(date) - clock_minutes_east() * INT64_C(60000000);
}

/* The date of changes. */
DWORD get_fattime(void)
{
    return to_card_date(clock_now());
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

/* ---- tree.h: by path ---- */

static Error info_by_path(FileTree *tree, const char *path, FileInfo *info)
{
    FatVolume *v = (FatVolume *)tree;
    char *fat_path;
    Error e = make_fat_path(v, path, &fat_path);

    if (e != OK)
        return e;
    e = find_with_id(v, fat_path, info);
    mem_free(fat_path);
    return e;
}

/* Is v->found, of this folder, that file? */
static Error check_same_file(FatVolume *v, const char *folder, const FileInfo *file, bool *is_same)
{
    const FILINFO *f = &v->found;
    FileInfo info = { .type = FILE_ORDINARY };

    *is_same = false;
    if ((f->fattrib & AM_DIR) || f->fsize != file->size ||
        from_card_date((uint32_t)f->fdate << 16 | f->ftime) != file->changed)
        return OK; /* without looking for its id, which takes long */
    char *path = mem_alloc(strlen(folder) + 1 + strlen(f->fname) + 1);
    if (!path)
        return ERROR_NO_MEMORY;
    sprintf(path, "%s/%s", folder, f->fname);
    Error e = find_id(v, path, &info);
    mem_free(path);
    *is_same = e == OK && info.id == file->id;
    return e;
}

/* name gets the one that is `asked` but for the capitals of ASCII, or, if file isn't NULL, the one of
 * that file. "" if there is none. */
static Error look_for_name(FatVolume *v, const char *folder, const char *asked,
                           const FileInfo *file, char name[NAME_SIZE])
{
    bool is_it = false;
    DIR dir;
    Error e = to_error(v, f_opendir(&dir, folder));

    name[0] = '\0';
    while (e == OK && !is_it) {
        e = to_error(v, f_readdir(&dir, &v->found));
        if (e != OK || !v->found.fname[0])
            break;
        if (file)
            e = check_same_file(v, folder, file, &is_it);
        else
            is_it = strcasecmp(v->found.fname, asked) == 0;
    }
    if (is_it)
        strcpy(name, v->found.fname);
    return e;
}

/* From a list of the folder, since f_stat gives back the name that it was asked for. */
static Error real_name(FileTree *tree, const char *path, char name[NAME_SIZE])
{
    FatVolume *v = (FatVolume *)tree;
    const char *slash = strrchr(path, '/'), *asked = slash ? slash + 1 : path;
    FileInfo file;
    char *fat_path;

    if (!*path)
        return ERROR_BAD_REQUEST;
    Error e = make_fat_path(v, path, &fat_path);
    if (e != OK)
        return e;
    e = find_with_id(v, fat_path, &file);
    fat_path[slash ? 2 + (slash - path) : 2] = '\0'; /* its folder */
    if (e == OK)
        e = look_for_name(v, fat_path, asked, NULL, name);
    if (e == OK && !name[0]) /* a short name, or capitals of other letters */
        e = look_for_name(v, fat_path, asked, &file, name);
    mem_free(fat_path);
    return e == OK && !name[0] ? ERROR_FILE_NOT_FOUND : e;
}

static Error read_link(FileTree *tree, const char *path, char *target, size_t size)
{
    FatVolume *v = (FatVolume *)tree;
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

static Error change(FileTree *tree, const char *path, const FileChanges *changes)
{
    FatVolume *v = (FatVolume *)tree;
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

static Error create_folder(FileTree *tree, const char *path)
{
    FatVolume *v = (FatVolume *)tree;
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

static Error create_link(FileTree *tree, const char *path, const char *target)
{
    FatVolume *v = (FatVolume *)tree;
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

static Error remove_path(FileTree *tree, const char *path)
{
    FatVolume *v = (FatVolume *)tree;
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
static Error remove_second_name(FatVolume *v, const char *fat_path)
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
    return to_error(v, result);
}

Error fat_remove_left(FileTree *tree, const char *path)
{
    FatVolume *v = (FatVolume *)tree;
    FileInfo info;
    char *fat_path;
    Error e = make_fat_path(v, path, &fat_path);

    if (e != OK)
        return e;
    e = find(v, fat_path, &info);
    if (e == OK) {
        if (v->mark_bit && !v->needs_repair)
            e = remove_found(v, fat_path, &info);
        else if (info.read_only)
            e = ERROR_FILE_READ_ONLY;
        else if (info.type != FILE_FOLDER)
            e = remove_second_name(v, fat_path);
    }
    mem_free(fat_path);
    return e;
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
        remove_second_name(v, to_path); /* the error of the rename is the one that counts */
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

static Error rename_path(FileTree *tree, const char *from, const char *to)
{
    FatVolume *v = (FatVolume *)tree;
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

static Error get_info(FileTree *tree, TreeInfo *info)
{
    static const char *const formats[] = {
        [FS_FAT12] = "FAT12", [FS_FAT16] = "FAT16", [FS_FAT32] = "FAT32", [FS_EXFAT] = "exFAT"
    };
    FatVolume *v = (FatVolume *)tree;
    char path[3];
    DWORD free;
    FATFS *fatfs;
    uint64_t cluster = (uint64_t)v->fatfs.csize * SECTOR_SIZE;
    Error e;

    write_fat_path(v, "", path);
    e = to_error(v, f_getfree(path, &free, &fatfs));
    if (e != OK)
        return e;
    *info = (TreeInfo){
        .size = (v->fatfs.n_fatent - 2) * cluster,
        .free = free * cluster,
        .read_only = v->sectors->read_only,
    };
    strcpy(info->format, formats[v->fatfs.fs_type]);
    return OK;
}

/* ---- tree.h: files ---- */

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

/* FatFs frees the space at once, but the entry on the card would lead to it until the next save,
 * and it may get another file's content. So the entry is cut first. */
static FRESULT cut_entry(FIL *fil, uint64_t size)
{
    FFOBJID whole = fil->obj;
    FRESULT result;

    fil->obj.objsize = size;
    if (size == 0) {
        fil->obj.sclust = 0;
        fil->obj.stat = 0;
        fil->obj.n_frag = 0;
    }
    fil->flag |= FIL_CHANGED;
    result = f_sync(fil);
    whole.n_frag = fil->obj.n_frag && size ? fil->obj.n_frag : 0;
    fil->obj = whole;
    return result;
}

static Error cut(FatVolume *v, FatFile *f, uint64_t size)
{
    FRESULT result = f_lseek(&f->fil, size);

    if (result == FR_OK && size < f_size(&f->fil))
        result = cut_entry(&f->fil, size);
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

static Error open_file(FileTree *tree, const char *path, unsigned how, File **file)
{
    FatVolume *v = (FatVolume *)tree;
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
    f->file.tree = tree;
    v->open++;
    *file = &f->file;
    return OK;
}

static Error read_file(File *file, uint64_t position, void *to, size_t size, size_t *got)
{
    FatVolume *v = (FatVolume *)file->tree;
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
    FatVolume *v = (FatVolume *)file->tree;
    FatFile *f = (FatFile *)file;
    Error e = check_write(v, f, position > UINT64_MAX - size ? UINT64_MAX : position + size);

    if (e == OK && position > UINT64_MAX - size)
        e = ERROR_FILE_TOO_BIG;
    if (e == OK && size && position > f_size(&f->fil))
        e = grow(v, f, position);
    return e == OK ? write_bytes(v, f, position, from, size, written) : e;
}

static Error set_file_size(File *file, uint64_t size)
{
    FatVolume *v = (FatVolume *)file->tree;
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

/* ---- Replacing all of a file. The new content goes to free space, one write of the entry leads to
 * it, and then the old space is freed ---- */

/* Makes this the file's content, with nothing in its buffer and nothing to save. */
static void use_content(FIL *fil, const FFOBJID *content)
{
    fil->obj = *content;
    fil->flag &= (BYTE)~(FIL_UNWRITTEN | FIL_CHANGED);
    fil->err = 0;
    fil->fptr = 0;
    fil->clust = 0;
    fil->sect = 0;
}

/* Frees the space of a content that the entry on the card doesn't lead to. */
static Error free_content(FatVolume *v, FIL *fil, FFOBJID content)
{
    FFOBJID kept = fil->obj;

    if (content.sclust == 0)
        return OK;
    if (content.objsize == 0) /* its first write failed */
        content.objsize = 1;  /* or f_truncate does nothing */
    use_content(fil, &content);
    Error e = to_error(v, f_truncate(fil));
    use_content(fil, &kept);
    return e;
}

/* On exFAT, FatFs can't free all of a new content that is in pieces before its entry is written. So
 * a full card has to be noticed before. */
static Error check_space(FatVolume *v, size_t size)
{
    size_t cluster = (size_t)v->fatfs.csize * SECTOR_SIZE;
    char path[3];
    FATFS *fatfs;
    DWORD free;

    if (v->fatfs.fs_type != FS_EXFAT)
        return OK;
    write_fat_path(v, "", path);
    Error e = to_error(v, f_getfree(path, &free, &fatfs));
    if (e != OK)
        return e;
    return size / cluster + (size % cluster != 0) > free ? ERROR_FILE_NO_SPACE : OK;
}

/* To free space, with nothing left in FatFs's memory but the entry. */
static Error write_content(FatVolume *v, FatFile *f, const void *from, size_t size)
{
    FIL *fil = &f->fil;
    size_t written = 0;
    Error e = write_bytes(v, f, 0, from, size, &written);

    if (e == OK && (fil->flag & FIL_UNWRITTEN)) {
        e = write_card(v, fil->sect, 1, fil->buf);
        if (e == OK)
            fil->flag &= (BYTE)~FIL_UNWRITTEN;
    }
    return e == OK ? write_all(v) : e;
}

static Error replace_file(File *file, const void *from, size_t size)
{
    FatVolume *v = (FatVolume *)file->tree;
    FatFile *f = (FatFile *)file;
    FIL *fil = &f->fil;
    Error e = check_write(v, f, size);

    if (e == OK)
        e = save(v, f);
    if (e == OK)
        e = check_space(v, size);
    if (e != OK)
        return e;

    FileInfo old_info = f->info;
    FFOBJID old = fil->obj, empty = old;
    empty.sclust = 0;
    empty.objsize = 0;
    empty.stat = 0;
    empty.n_frag = 0;
    use_content(fil, &empty);
    e = write_content(v, f, from, size);
    if (e != OK) {
        FFOBJID unused = fil->obj;

        use_content(fil, &old);
        free_content(v, fil, unused); /* the first error is the one that counts */
        f->info = old_info;
        return e;
    }
    end_change(v, f, FR_OK);
    e = to_error(v, f_sync(fil));
    if (e != OK) { /* the entry on the card may lead to either, so neither can be freed */
        use_content(fil, &old);
        fil->flag |= FIL_CHANGED;
        f->info = old_info;
        return e;
    }
    e = free_content(v, fil, old);
    if (e == OK && v->fatfs.fs_type == FS_FAT32) { /* the card has a count of its free space */
        fil->flag |= FIL_CHANGED;
        e = save(v, f);
    }
    if (e != OK && e != ERROR_GONE) /* the file is right */
        log_error("fs", "the old space of a file is lost until a repair: %s", error_text(e));
    return OK;
}

static Error flush_file(File *file)
{
    FatVolume *v = (FatVolume *)file->tree;
    Error e = save(v, (FatFile *)file);

    if (e == OK)
        e = write_table(v);
    return e == OK ? flush_card(v) : e;
}

static Error info_of_file(File *file, FileInfo *info)
{
    *info = ((FatFile *)file)->info;
    info->size = f_size(&((FatFile *)file)->fil);
    return OK;
}

static Error close_file(File *file)
{
    FatVolume *v = (FatVolume *)file->tree;
    Error e = to_error(v, f_close(&((FatFile *)file)->fil));

    v->open--;
    mem_free(file);
    return e;
}

/* ---- tree.h: folders ---- */

static Error open_folder(FileTree *tree, const char *path, Folder **folder)
{
    FatVolume *v = (FatVolume *)tree;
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
    f->folder.tree = tree;
    f->failed = OK;
    v->open++;
    *folder = &f->folder;
    return OK;
}

static Error next_in_folder(Folder *folder, char name[NAME_SIZE], FileInfo *info)
{
    FatVolume *v = (FatVolume *)folder->tree;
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
    FatVolume *v = (FatVolume *)folder->tree;

    f_closedir(&((FatFolder *)folder)->dir);
    v->open--;
    mem_free(folder);
}

/* ---- Mounting ---- */

static const TreeFunctions functions = {
    .open = open_file,
    .file_read = read_file,
    .file_write = write_file,
    .file_set_size = set_file_size,
    .file_replace = replace_file,
    .file_flush = flush_file,
    .file_info = info_of_file,
    .file_close = close_file,
    .info_by_path = info_by_path,
    .real_name = real_name,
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

Error fat_mount(Sectors *sectors, FileTree **tree)
{
    Partition partition;
    FatVolume *v;
    unsigned drive = 0;
    char path[3];
    Error e;

    *tree = NULL;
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
    v->tree.functions = &functions;
    v->sectors = sectors;
    v->first = partition.first;
    v->count = partition.count;
    v->drive = drive;
    mounted[drive] = v;
    write_fat_path(v, "", path);
    e = to_error(v, f_mount(&v->fatfs, path, 1));
    if (e == OK)
        e = find_mark(v);
    if (e != OK) {
        fat_unmount(&v->tree);
        return e;
    }
    *tree = &v->tree;
    return OK;
}

Error fat_unmount(FileTree *tree)
{
    FatVolume *v = (FatVolume *)tree;
    char path[3];

    if (v->open)
        return ERROR_FILE_OPEN;
    write_fat_path(v, "", path);
    f_mount(NULL, path, 0);
    mounted[v->drive] = NULL;
    mem_free(v);
    return OK;
}

bool fat_is_unsaved(const FileTree *tree)
{
    const FatVolume *v = (const FatVolume *)tree;

    return v->unsaved || v->fatfs.wflag;
}

bool fat_needs_repair(const FileTree *tree)
{
    return ((const FatVolume *)tree)->needs_repair;
}

Error fat_finish(FileTree *tree)
{
    FatVolume *v = (FatVolume *)tree;
    Error e;

    if (!fat_is_unsaved(tree))
        return OK;
    e = write_all(v);
    if (e == OK && v->sectors->lost)
        v->needs_repair = true;
    if (e == OK && !v->needs_repair)
        e = set_mark(v, false);
    if (e == OK)
        v->unsaved = false;
    return e;
}
