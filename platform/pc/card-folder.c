/* The emulator's SD card as a folder of the PC: a FileTree whose files are Linux's own. fs mounts it
 * as "sd", with kernel/fs/files.c above it, so here each file is open once, nothing that is open is
 * removed or renamed, and one call comes at a time.
 * It behaves as a card: it ignores capitals, and what a card can't have is hidden. */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include "clock.h"
#include "fs/files.h"
#include "fs/tree.h"
#include "log.h"
#include "pc.h"
#include "platform.h"

/* FatFs's table of capitals. Not with ff.h, whose DIR isn't Linux's. */
uint32_t ff_wtoupper(uint32_t character);

#define NAME_MAX_UNITS 255 /* in UTF-16, as on a card */
#define LINUX_NAME_SIZE (NAME_MAX + 1)
#define TARGET_MAX 1023
#define NOTES 64
#define US_PER_S 1000000

typedef struct {
    FileTree tree;
    int fd; /* the folder. Never closed: it has the lock */
    bool read_only;
    uint64_t noted[NOTES]; /* what the log has already said, as hashes */
    unsigned note_count;
} CardFolder;

typedef struct {
    File file;
    int fd;
    bool may_write;
    char path[]; /* for the log */
} OpenFile;

typedef struct {
    Folder folder;
    DIR *dir;
    Error failed;
    char **names; /* sorted. NULL: already given */
    size_t count, capacity, next;
    char path[]; /* for the log */
} List;

/* What a path leads to. */
typedef struct {
    int folder;           /* where it is or would be */
    char name[LINUX_NAME_SIZE]; /* as it is there, or else as asked for. "." for the main folder */
    const char *asked;    /* the last name of the path */
    bool is_there;
    bool is_hidden; /* there is something, which nobody may see */
    struct stat stat;
} Found;

/* ---- Errors ---- */

/* From errno. changes: the call would have changed something. */
static Error explain(const char *action, const char *path, bool changes)
{
    int error = errno;

    switch (error) {
    case ENOENT:
        return ERROR_FILE_NOT_FOUND;
    case EEXIST:
        return ERROR_FILE_EXISTS;
    case ENOTDIR:
        return ERROR_FILE_NOT_FOLDER;
    case EISDIR:
        return ERROR_FILE_IS_FOLDER;
    case ELOOP:
        return ERROR_FILE_IS_LINK;
    case ENOTEMPTY:
        return ERROR_FILE_NOT_EMPTY;
    case ENOSPC:
    case EDQUOT:
        return ERROR_FILE_NO_SPACE;
    case EFBIG:
        return ERROR_FILE_TOO_BIG;
    case ENOMEM:
    case EMFILE:
    case ENFILE:
        return ERROR_NO_MEMORY;
    case EROFS:
    case EACCES:
    case EPERM:
        if (changes)
            return ERROR_FILE_READ_ONLY;
    }
    log_error("sd", "cannot %s \"%s\": %s", action, path, strerror(error));
    return ERROR_DISK_DAMAGED;
}

/* ---- Names ---- */

/* The character that starts here, and its size in UTF-8, or 0 if it isn't one. */
static size_t read_character(const char *text, uint32_t *character)
{
    static const uint32_t least[] = { 0, 0, 0x80, 0x800, 0x10000 }; /* for each size */
    const unsigned char *c = (const unsigned char *)text;
    size_t size = c[0] < 0x80 ? 1 : c[0] < 0xc0 ? 0 : c[0] < 0xe0 ? 2 : c[0] < 0xf0 ? 3
                : c[0] < 0xf8 ? 4 : 0;
    uint32_t value = size == 1 ? c[0] : size ? c[0] & (0x7fu >> size) : 0;

    for (size_t i = 1; i < size; i++) {
        if ((c[i] & 0xc0) != 0x80) /* the final zero too */
            return 0;
        value = value << 6 | (c[i] & 0x3f);
    }
    if (size == 0 || value < least[size] || value > 0x10ffff || (value >= 0xd800 && value < 0xe000))
        return 0;
    *character = value;
    return size;
}

typedef enum {
    NAME_GOOD,
    NAME_BAD,
    NAME_ENDS_BADLY, /* a dot or a space, which FAT drops: nothing on a card has such a name */
} NameState;

static NameState check_name(const char *name, size_t length)
{
    size_t units = 0, size;
    uint32_t c;

    if (length == 0 || length > NAME_MAX || (length == 1 && name[0] == '.') ||
        (length == 2 && name[0] == '.' && name[1] == '.'))
        return NAME_BAD;
    for (size_t at = 0; at < length; at += size) {
        size = read_character(name + at, &c);
        if (size == 0 || c < ' ' || (c < 0x80 && strchr("\\:*?\"<>|\x7f", (int)c)))
            return NAME_BAD;
        units += c > 0xffff ? 2 : 1;
    }
    if (units > NAME_MAX_UNITS)
        return NAME_BAD;
    return name[length - 1] == '.' || name[length - 1] == ' ' ? NAME_ENDS_BADLY : NAME_GOOD;
}

/* may_be_new: what isn't there will be created. */
static Error check_path(const char *path, bool may_be_new)
{
    while (*path) {
        size_t length = strcspn(path, "/");
        NameState state = check_name(path, length);
        bool is_last = !path[length];

        if (state == NAME_BAD || (state == NAME_ENDS_BADLY && is_last && may_be_new))
            return ERROR_FILE_BAD_NAME;
        if (state == NAME_ENDS_BADLY)
            return ERROR_FILE_NOT_FOUND;
        if (is_last)
            return OK;
        path += length + 1;
        if (!*path) /* a "/" at the end */
            return ERROR_FILE_BAD_NAME;
    }
    return OK;
}

/* The order without capitals of two good names; 0: on a card they are the same. */
static int compare_ignoring_capitals(const char *a, const char *b)
{
    while (*a && *b) {
        uint32_t in_a = 0, in_b = 0;

        a += read_character(a, &in_a);
        b += read_character(b, &in_b);
        in_a = ff_wtoupper(in_a);
        in_b = ff_wtoupper(in_b);
        if (in_a != in_b)
            return in_a < in_b ? -1 : 1;
    }
    return (*a != '\0') - (*b != '\0');
}

/* For qsort: those that are the same on a card come together, in the order of their bytes. */
static int compare_names(const void *a, const void *b)
{
    const char *name_a = *(char *const *)a, *name_b = *(char *const *)b;
    int order = compare_ignoring_capitals(name_a, name_b);

    return order ? order : strcmp(name_a, name_b);
}

/* ---- Details ---- */

static bool is_visible(mode_t mode)
{
    return S_ISREG(mode) || S_ISDIR(mode) || S_ISLNK(mode);
}

static uint64_t id_of(const struct stat *s)
{
    /* The device counts too: another disk may be mounted inside the folder. */
    uint64_t id = s->st_ino + s->st_dev * UINT64_C(0x9e3779b97f4a7c15);

    return id ? id : 1;
}

static int64_t to_us(struct timespec t)
{
    const int64_t most = INT64_MAX / US_PER_S - 1;
    int64_t seconds = t.tv_sec > most ? most : t.tv_sec < -most ? -most : t.tv_sec;

    return seconds * US_PER_S + t.tv_nsec / 1000;
}

/* The two times that Linux wants: that of the last read stays as it is. */
static void to_times(int64_t us, struct timespec times[2])
{
    int64_t rest = us % US_PER_S;

    if (rest < 0)
        rest += US_PER_S;
    times[0] = (struct timespec){ .tv_nsec = UTIME_OMIT };
    times[1] = (struct timespec){ .tv_sec = (us - rest) / US_PER_S, .tv_nsec = rest * 1000 };
}

static bool has_read_only_mark(const struct stat *s)
{
    return !S_ISLNK(s->st_mode) && !(s->st_mode & S_IWUSR);
}

static void fill_info(const struct stat *s, FileInfo *info)
{
    *info = (FileInfo){
        .type = S_ISDIR(s->st_mode) ? FILE_FOLDER : S_ISLNK(s->st_mode) ? FILE_LINK : FILE_ORDINARY,
        .size = S_ISDIR(s->st_mode) ? 0 : (uint64_t)s->st_size,
        .changed = to_us(s->st_mtim),
        .executable = S_ISREG(s->st_mode) && (s->st_mode & S_IXUSR),
        .read_only = has_read_only_mark(s),
        .id = id_of(s),
    };
}

/* The emulator's clock isn't the PC's, so Linux's own date is replaced. If it can't be, because the
 * file belongs to another user, Linux's stays. */
static void date_file(int fd)
{
    struct timespec times[2];

    to_times(clock_now(), times);
    (void)!futimens(fd, times);
}

static void date_place(const Found *p)
{
    struct timespec times[2];

    to_times(clock_now(), times);
    (void)!utimensat(p->folder, p->name, times, AT_SYMLINK_NOFOLLOW);
}

/* ---- What the log says only once ---- */

static uint64_t add_to_hash(uint64_t hash, const char *text)
{
    do /* the final zero too */
        hash = (hash ^ (unsigned char)*text) * UINT64_C(0x100000001b3);
    while (*text++);
    return hash;
}

/* Is this the first time, for these names in this folder? */
static bool note(CardFolder *v, int folder, const char *name, const char *other)
{
    struct stat s = { 0 };

    fstat(folder, &s);
    uint64_t hash = add_to_hash(add_to_hash(id_of(&s), name), other);
    for (unsigned i = 0; i < v->note_count; i++)
        if (v->noted[i] == hash)
            return false;
    if (v->note_count == NOTES)
        return false;
    v->noted[v->note_count++] = hash;
    return true;
}

static void note_hidden(CardFolder *v, int folder, const char *name, const char *why)
{
    char text[LINUX_NAME_SIZE];
    size_t length = 0, size;
    uint32_t c;

    if (!note(v, folder, name, ""))
        return;
    for (; *name; name += size) { /* the log is text */
        size = read_character(name, &c);
        if (size == 0 || c < ' ' || c == 0x7f) {
            size = 1;
            text[length++] = '?';
        } else {
            memcpy(text + length, name, size);
            length += size;
        }
    }
    text[length] = '\0';
    log_info("sd", "\"%s\" can't be used: %s", text, why);
}

/* ---- Finding ---- */

static DIR *open_dir(int folder, const char *name)
{
    int fd = openat(folder, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    DIR *dir = fd < 0 ? NULL : fdopendir(fd);

    if (fd >= 0 && !dir) {
        int error = errno;

        close(fd);
        errno = error;
    }
    return dir;
}

/* The next one but "." and "..". NULL at the end, and then errno is 0, or says what failed. */
static struct dirent *next_entry(DIR *dir)
{
    struct dirent *entry;

    do {
        errno = 0;
        entry = readdir(dir);
    } while (entry && (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0));
    return entry;
}

static bool is_visible_entry(DIR *dir, const struct dirent *entry)
{
    struct stat s;

    if (entry->d_type != DT_UNKNOWN)
        return is_visible(DTTOIF(entry->d_type));
    return fstatat(dirfd(dir), entry->d_name, &s, AT_SYMLINK_NOFOLLOW) == 0 &&
           is_visible(s.st_mode);
}

/* Puts in p->name how the folder writes it, if it is there with other capitals: the first in the
 * order of the bytes, and something hidden only if there is nothing else. */
static Error find_other_capitals(Found *p, const char *path)
{
    char best[LINUX_NAME_SIZE] = "";
    bool best_is_visible = false;
    struct dirent *entry;
    DIR *dir = open_dir(p->folder, ".");

    if (!dir)
        return explain("list the folder of", path, false);
    while ((entry = next_entry(dir))) {
        const char *name = entry->d_name;

        if (check_name(name, strlen(name)) != NAME_GOOD ||
            compare_ignoring_capitals(name, p->name) != 0)
            continue;
        bool visible = is_visible_entry(dir, entry);
        if (!best[0] || (visible && !best_is_visible) ||
            (visible == best_is_visible && strcmp(name, best) < 0)) {
            strcpy(best, name);
            best_is_visible = visible;
        }
    }
    Error e = errno ? explain("list the folder of", path, false) : OK;
    closedir(dir);
    if (e == OK && best[0])
        strcpy(p->name, best);
    return e;
}

/* Asks Linux for p->name, exactly as it is. */
static Error look(CardFolder *v, Found *p, const char *path)
{
    p->is_there = p->is_hidden = false;
    if (fstatat(p->folder, p->name, &p->stat, AT_SYMLINK_NOFOLLOW) < 0)
        return errno == ENOENT ? OK : explain("find", path, false);
    p->is_there = is_visible(p->stat.st_mode);
    p->is_hidden = !p->is_there;
    if (p->is_hidden)
        note_hidden(v, p->folder, p->name, "not a file, a folder or a link");
    return OK;
}

static void leave(const CardFolder *v, Found *p)
{
    if (p->folder != v->fd)
        close(p->folder);
}

/* The folder of the next name, from the place of this one. */
static Error enter(const CardFolder *v, Found *p, const char *path)
{
    if (!p->is_there)
        return ERROR_FILE_NOT_FOUND;
    if (!S_ISDIR(p->stat.st_mode))
        return S_ISLNK(p->stat.st_mode) ? ERROR_FILE_IS_LINK : ERROR_FILE_NOT_FOLDER;
    int fd = openat(p->folder, p->name, O_PATH | O_NOFOLLOW | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0)
        return explain("find", path, false);
    leave(v, p);
    p->folder = fd;
    return OK;
}

/* Goes through the path name by name, since Linux would follow the links of a whole one. That
 * nothing is there is OK too. After OK, and only then, `leave` is needed. */
static Error find(CardFolder *v, const char *path, bool may_be_new, Found *p)
{
    Error e = check_path(path, may_be_new);

    if (e != OK)
        return e;
    p->folder = v->fd;
    p->asked = path;
    if (!*path) {
        strcpy(p->name, ".");
        return look(v, p, path);
    }
    for (;;) {
        size_t length = strcspn(p->asked, "/");

        memcpy(p->name, p->asked, length);
        p->name[length] = '\0';
        e = look(v, p, path);
        if (e == OK && !p->is_there && !p->is_hidden) {
            e = find_other_capitals(p, path);
            if (e == OK && strncmp(p->name, p->asked, length) != 0)
                e = look(v, p, path);
        }
        if (e == OK && !p->asked[length])
            return OK;
        if (e == OK)
            e = enter(v, p, path);
        if (e != OK) {
            leave(v, p);
            return e;
        }
        p->asked += length + 1;
    }
}

/* The same, but it must be there. */
static Error find_existing(CardFolder *v, const char *path, Found *p)
{
    Error e = find(v, path, false, p);

    if (e == OK && !p->is_there) {
        leave(v, p);
        e = ERROR_FILE_NOT_FOUND;
    }
    return e;
}

/* The same, but nothing may be there, and it must be possible to create it. */
static Error find_free(CardFolder *v, const char *path, Found *p)
{
    Error e = find(v, path, true, p);

    if (e != OK)
        return e;
    if (p->is_there || p->is_hidden)
        e = ERROR_FILE_EXISTS;
    else if (v->read_only)
        e = ERROR_FILE_READ_ONLY;
    if (e != OK)
        leave(v, p);
    return e;
}

/* ---- By path ---- */

static Error info_by_path(FileTree *tree, const char *path, FileInfo *info)
{
    CardFolder *v = (CardFolder *)tree;
    Found p;
    Error e = find_existing(v, path, &p);

    if (e != OK)
        return e;
    fill_info(&p.stat, info);
    leave(v, &p);
    return OK;
}

static Error real_name(FileTree *tree, const char *path, char name[NAME_SIZE])
{
    CardFolder *v = (CardFolder *)tree;
    Found p;

    if (!*path)
        return ERROR_BAD_REQUEST;
    Error e = find_existing(v, path, &p);
    if (e != OK)
        return e;
    strcpy(name, p.name);
    leave(v, &p);
    return OK;
}

static mode_t change_mode(mode_t mode, const FileChanges *changes)
{
    if (changes->set_executable)
        mode = changes->executable ? mode | (mode & 0444) >> 2 : mode & ~(mode_t)0111;
    if (changes->set_read_only)
        mode = changes->read_only ? mode & ~(mode_t)0222 : mode | S_IWUSR;
    return mode;
}

static Error change_found(const Found *p, const char *path, const FileChanges *changes)
{
    mode_t before = p->stat.st_mode & 07777, after = change_mode(before, changes);
    struct timespec times[2];

    if ((S_ISLNK(p->stat.st_mode) && (changes->set_executable || changes->set_read_only)) ||
        (S_ISDIR(p->stat.st_mode) && changes->set_executable))
        return ERROR_NOT_SUPPORTED;
    if (after != before && fchmodat(p->folder, p->name, after, AT_SYMLINK_NOFOLLOW) < 0)
        return explain("change the marks of", path, true);
    if (!changes->set_changed)
        return OK;
    to_times(changes->changed, times);
    return utimensat(p->folder, p->name, times, AT_SYMLINK_NOFOLLOW) < 0
               ? explain("change the date of", path, true)
               : OK;
}

static Error change(FileTree *tree, const char *path, const FileChanges *changes)
{
    CardFolder *v = (CardFolder *)tree;
    Found p;

    if (!*path)
        return ERROR_BAD_REQUEST;
    Error e = find_existing(v, path, &p);
    if (e != OK)
        return e;
    e = v->read_only ? ERROR_FILE_READ_ONLY : change_found(&p, path, changes);
    leave(v, &p);
    return e;
}

static Error create_folder(FileTree *tree, const char *path)
{
    CardFolder *v = (CardFolder *)tree;
    Found p;
    Error e = find_free(v, path, &p);

    if (e != OK)
        return e;
    if (mkdirat(p.folder, p.name, 0777) < 0)
        e = explain("create", path, true);
    else
        date_place(&p);
    leave(v, &p);
    return e;
}

static bool is_target(const char *target)
{
    size_t length = strlen(target);

    for (const char *c = target; *c; c++)
        if ((unsigned char)*c < ' ' || *c == 0x7f)
            return false;
    return length > 0 && length <= TARGET_MAX;
}

static Error create_link(FileTree *tree, const char *path, const char *target)
{
    CardFolder *v = (CardFolder *)tree;
    Found p;

    if (!is_target(target))
        return ERROR_BAD_REQUEST;
    Error e = find_free(v, path, &p);
    if (e != OK)
        return e;
    if (symlinkat(target, p.folder, p.name) < 0)
        e = explain("create", path, true);
    else
        date_place(&p);
    leave(v, &p);
    return e;
}

static Error read_link(FileTree *tree, const char *path, char *target, size_t size)
{
    CardFolder *v = (CardFolder *)tree;
    char text[TARGET_MAX + 1]; /* one made on the PC may be longer, and then it isn't given */
    Found p;
    Error e = find_existing(v, path, &p);

    if (e != OK)
        return e;
    if (!S_ISLNK(p.stat.st_mode)) {
        e = ERROR_BAD_REQUEST;
    } else {
        ssize_t length = readlinkat(p.folder, p.name, text, sizeof text);

        if (length < 0) {
            e = explain("read the link", path, false);
        } else if ((size_t)length >= size || (size_t)length > TARGET_MAX) {
            e = ERROR_BAD_REQUEST;
        } else {
            memcpy(target, text, (size_t)length);
            target[length] = '\0';
        }
    }
    leave(v, &p);
    return e;
}

static Error remove_path(FileTree *tree, const char *path)
{
    CardFolder *v = (CardFolder *)tree;
    Found p;

    if (!*path)
        return ERROR_BAD_REQUEST;
    Error e = find_existing(v, path, &p);
    if (e != OK)
        return e;
    if (v->read_only || has_read_only_mark(&p.stat))
        e = ERROR_FILE_READ_ONLY;
    else if (unlinkat(p.folder, p.name, S_ISDIR(p.stat.st_mode) ? AT_REMOVEDIR : 0) < 0)
        e = explain("remove", path, true);
    leave(v, &p);
    return e;
}

/* Counts what is hidden too. */
static Error check_empty(const Found *p, const char *path)
{
    DIR *dir = open_dir(p->folder, p->name);

    if (!dir)
        return explain("list", path, false);
    Error e = next_entry(dir) ? ERROR_FILE_NOT_EMPTY
              : errno         ? explain("list", path, false)
                              : OK;
    closedir(dir);
    return e;
}

static bool is_same_folder(int a, int b)
{
    struct stat in_a, in_b;

    return fstat(a, &in_a) == 0 && fstat(b, &in_b) == 0 && id_of(&in_a) == id_of(&in_b);
}

static Error rename_place(const Found *from, const Found *to, const char *to_name,
                          const char *path)
{
    if (renameat(from->folder, from->name, to->folder, to_name) == 0)
        return OK;
    return errno == EINVAL ? ERROR_BAD_REQUEST /* a folder inside itself */
                           : explain("rename", path, true);
}

static Error rename_found(const Found *from, const Found *to, const char *from_path,
                          const char *to_path)
{
    bool is_same_file = to->is_there && id_of(&from->stat) == id_of(&to->stat);
    Error e = OK;

    if (to->is_hidden)
        return ERROR_FILE_EXISTS;
    if (to->is_there && !is_same_file && has_read_only_mark(&to->stat))
        return ERROR_FILE_READ_ONLY;
    /* files.c moves a folder there only to replace it by another, since it saw nothing in it. */
    if (S_ISDIR(from->stat.st_mode) &&
        strncmp(to_path, REMOVED_FOLDER "/", sizeof REMOVED_FOLDER) == 0)
        e = check_empty(from, from_path);
    if (e != OK)
        return e;

    if (!is_same_file) {
        e = rename_place(from, to, to->name, from_path);
    } else if (strcmp(from->name, to->name) != 0 || !is_same_folder(from->folder, to->folder)) {
        /* Two hard links: Linux would do nothing, and say that it worked. */
        if (unlinkat(from->folder, from->name, 0) < 0)
            e = explain("rename", from_path, true);
    }
    /* What was there keeps its name, which may have other capitals than the one asked for. */
    if (e == OK && strcmp(to->name, to->asked) != 0)
        e = rename_place(to, to, to->asked, from_path);
    return e;
}

static Error rename_path(FileTree *tree, const char *from_path, const char *to_path)
{
    CardFolder *v = (CardFolder *)tree;
    Found from, to;

    if (!*from_path || !*to_path)
        return ERROR_BAD_REQUEST;
    Error e = find_existing(v, from_path, &from);
    if (e != OK)
        return e;
    e = find(v, to_path, true, &to);
    if (e == OK) {
        e = v->read_only ? ERROR_FILE_READ_ONLY : rename_found(&from, &to, from_path, to_path);
        leave(v, &to);
    }
    leave(v, &from);
    return e;
}

static Error get_info(FileTree *tree, TreeInfo *info)
{
    CardFolder *v = (CardFolder *)tree;
    struct statvfs s;

    if (fstatvfs(v->fd, &s) < 0)
        return explain("measure the disk of", "", false);
    *info = (TreeInfo){ .format = "folder", .size = (uint64_t)s.f_blocks * s.f_frsize,
                          .free = (uint64_t)s.f_bavail * s.f_frsize, .read_only = v->read_only };
    return OK;
}

/* ---- Files ---- */

/* Opens what `find` found, or creates it. */
static Error open_found(const CardFolder *v, const Found *p, OpenFile *f, unsigned how)
{
    bool is_new = !p->is_there;
    /* Without O_NONBLOCK, a FIFO that came here just now would wait for its other side. */
    int flags = O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC | (how & OPEN_WRITE ? O_RDWR : O_RDONLY);
    struct stat s;

    if ((p->is_there || p->is_hidden) && (how & OPEN_NEW))
        return ERROR_FILE_EXISTS;
    if (p->is_hidden)
        return how & OPEN_CREATE ? ERROR_FILE_EXISTS : ERROR_FILE_NOT_FOUND;
    if (is_new && !(how & (OPEN_CREATE | OPEN_NEW)))
        return ERROR_FILE_NOT_FOUND;
    if (!is_new && !S_ISREG(p->stat.st_mode))
        return S_ISDIR(p->stat.st_mode) ? ERROR_FILE_IS_FOLDER : ERROR_FILE_IS_LINK;
    /* Not left to Linux, which lets root do anything. */
    if ((how & OPEN_WRITE) && (v->read_only || (!is_new && has_read_only_mark(&p->stat))))
        return ERROR_FILE_READ_ONLY;

    f->fd = openat(p->folder, p->name, flags | (is_new ? O_CREAT | O_EXCL : 0), 0666);
    if (f->fd < 0)
        return explain(is_new ? "create" : "open", f->path, how & OPEN_WRITE);
    Error e = OK;
    if (fstat(f->fd, &s) < 0)
        e = explain("open", f->path, false);
    else if (!S_ISREG(s.st_mode))
        e = ERROR_FILE_NOT_FOUND;
    else if ((how & OPEN_EMPTY) && !is_new && ftruncate(f->fd, 0) < 0)
        e = explain("empty", f->path, true);
    if (e != OK)
        close(f->fd);
    else if (is_new || (how & OPEN_EMPTY))
        date_file(f->fd);
    return e;
}

static Error open_file(FileTree *tree, const char *path, unsigned how, File **file)
{
    CardFolder *v = (CardFolder *)tree;
    Found p;
    Error e = find(v, path, how & (OPEN_CREATE | OPEN_NEW), &p);

    if (e != OK)
        return e;
    OpenFile *f = mem_alloc(sizeof *f + strlen(path) + 1);
    if (f) {
        *f = (OpenFile){ .file.tree = tree, .may_write = how & OPEN_WRITE };
        strcpy(f->path, path);
        e = open_found(v, &p, f, how);
    } else {
        e = ERROR_NO_MEMORY;
    }
    leave(v, &p);
    if (e == OK)
        *file = &f->file;
    else
        mem_free(f);
    return e;
}

static Error read_file(File *file, uint64_t position, void *to, size_t size, size_t *got)
{
    OpenFile *f = (OpenFile *)file;

    if (position > INT64_MAX) /* no file is so long */
        return OK;
    if (size > INT64_MAX - position)
        size = INT64_MAX - position;
    while (*got < size) {
        ssize_t n = pread(f->fd, (uint8_t *)to + *got, size - *got, (off_t)(position + *got));

        if (n == 0)
            break;
        if (n > 0)
            *got += (size_t)n;
        else if (errno != EINTR)
            return explain("read", f->path, false);
    }
    return OK;
}

static Error get_size(const OpenFile *f, uint64_t *size)
{
    struct stat s;

    if (fstat(f->fd, &s) < 0)
        return explain("look at", f->path, false);
    *size = (uint64_t)s.st_size;
    return OK;
}

/* Linux would make a gap of any size, and only later find that it doesn't fit. */
static Error check_gap(const OpenFile *f, uint64_t gap)
{
    struct statvfs s;

    if (fstatvfs(f->fd, &s) < 0)
        return explain("measure the disk of", f->path, false);
    return gap > (uint64_t)s.f_bavail * s.f_frsize ? ERROR_FILE_NO_SPACE : OK;
}

static Error write_bytes(OpenFile *f, uint64_t position, const void *from, size_t size,
                         size_t *written)
{
    Error e = OK;

    while (e == OK && *written < size) {
        ssize_t n = pwrite(f->fd, (const uint8_t *)from + *written, size - *written,
                           (off_t)(position + *written));

        if (n > 0)
            *written += (size_t)n;
        else if (n == 0)
            e = ERROR_FILE_NO_SPACE;
        else if (errno != EINTR)
            e = explain("write to", f->path, true);
    }
    if (*written > 0)
        date_file(f->fd);
    return e;
}

static Error write_file(File *file, uint64_t position, const void *from, size_t size,
                        size_t *written)
{
    OpenFile *f = (OpenFile *)file;
    uint64_t end;

    if (!f->may_write)
        return ERROR_FILE_READ_ONLY;
    if (size == 0)
        return OK;
    if (position > INT64_MAX || size > INT64_MAX - position)
        return ERROR_FILE_TOO_BIG;
    Error e = get_size(f, &end);
    if (e == OK && position > end)
        e = check_gap(f, position - end);
    return e == OK ? write_bytes(f, position, from, size, written) : e;
}

static Error set_file_size(File *file, uint64_t size)
{
    OpenFile *f = (OpenFile *)file;
    uint64_t before;

    if (!f->may_write)
        return ERROR_FILE_READ_ONLY;
    if (size > INT64_MAX)
        return ERROR_FILE_TOO_BIG;
    Error e = get_size(f, &before);
    if (e == OK && size > before)
        e = check_gap(f, size - before);
    if (e != OK || size == before)
        return e;
    while (ftruncate(f->fd, (off_t)size) < 0)
        if (errno != EINTR)
            return explain("change the size of", f->path, true);
    date_file(f->fd);
    return OK;
}

static Error flush_file(File *file)
{
    OpenFile *f = (OpenFile *)file;

    return f->may_write && fsync(f->fd) < 0 ? explain("save", f->path, true) : OK;
}

/* Makes sure that so many bytes fit. If not, the file is as it was. */
static Error reserve(const OpenFile *f, size_t size)
{
    struct stat before;

    if (fstat(f->fd, &before) < 0)
        return explain("look at", f->path, false);
    Error e = size > (uint64_t)before.st_size ? check_gap(f, size - (uint64_t)before.st_size) : OK;
    if (e != OK || size == 0)
        return e;
    int error;
    do
        error = posix_fallocate(f->fd, 0, (off_t)size);
    while (error == EINTR);
    if (error == 0)
        return OK;
    struct timespec times[2] = { { .tv_nsec = UTIME_OMIT }, before.st_mtim };
    (void)!ftruncate(f->fd, before.st_size); /* it may have grown */
    (void)!futimens(f->fd, times);
    errno = error;
    return explain("write to", f->path, true);
}

/* In place, and not beside the old one, so that a program of the PC that has it open goes on with the
 * same file. If the emulator is killed in the middle, half is new. */
static Error replace_file(File *file, const void *from, size_t size)
{
    OpenFile *f = (OpenFile *)file;
    size_t written = 0;

    if (!f->may_write)
        return ERROR_FILE_READ_ONLY;
    if (size > INT64_MAX)
        return ERROR_FILE_TOO_BIG;
    Error e = reserve(f, size);
    if (e == OK)
        e = write_bytes(f, 0, from, size, &written);
    if (e == OK)
        e = set_file_size(file, size);
    if (e != OK)
        return e;
    date_file(f->fd);
    return flush_file(file);
}

static Error info_of_file(File *file, FileInfo *info)
{
    OpenFile *f = (OpenFile *)file;
    struct stat s;

    if (fstat(f->fd, &s) < 0)
        return explain("look at", f->path, false);
    fill_info(&s, info);
    return OK;
}

static Error close_file(File *file)
{
    OpenFile *f = (OpenFile *)file;
    /* Linux closes it also after EINTR. */
    Error e = close(f->fd) < 0 && errno != EINTR ? explain("save", f->path, true) : OK;

    mem_free(f);
    return e;
}

/* ---- Lists ---- */

static bool add_name(List *f, const char *name)
{
    if (f->count == f->capacity) {
        size_t capacity = f->capacity ? 2 * f->capacity : 32;
        char **names = mem_alloc(capacity * sizeof *names);

        if (!names)
            return false;
        if (f->count)
            memcpy(names, f->names, f->count * sizeof *names);
        mem_free(f->names);
        f->names = names;
        f->capacity = capacity;
    }
    char *copy = mem_alloc(strlen(name) + 1);
    if (!copy)
        return false;
    strcpy(copy, name);
    f->names[f->count++] = copy;
    return true;
}

static Error read_names(CardFolder *v, List *f)
{
    struct dirent *entry;

    while ((entry = next_entry(f->dir))) {
        const char *name = entry->d_name;

        if (check_name(name, strlen(name)) != NAME_GOOD)
            note_hidden(v, dirfd(f->dir), name, "a card can't have this name");
        else if (!is_visible_entry(f->dir, entry))
            note_hidden(v, dirfd(f->dir), name, "not a file, a folder or a link");
        else if (!add_name(f, name))
            return ERROR_NO_MEMORY;
    }
    return errno ? explain("list", f->path, false) : OK;
}

/* Of those that differ only in capitals, only the first stays. The names are sorted. */
static void drop_repeated(CardFolder *v, List *f)
{
    size_t kept = 0;

    for (size_t i = 0; i < f->count; i++) {
        char *name = f->names[i];

        if (kept == 0 || compare_ignoring_capitals(f->names[kept - 1], name) != 0) {
            f->names[kept++] = name;
            continue;
        }
        if (note(v, dirfd(f->dir), f->names[kept - 1], name))
            log_info("sd", "\"%s\" isn't in lists: \"%s\" differs from it only in capitals", name,
                     f->names[kept - 1]);
        mem_free(name);
    }
    f->count = kept;
}

static void close_folder(Folder *folder)
{
    List *f = (List *)folder;

    for (size_t i = f->next; i < f->count; i++)
        mem_free(f->names[i]);
    mem_free(f->names);
    closedir(f->dir);
    mem_free(f);
}

static Error open_folder(FileTree *tree, const char *path, Folder **folder)
{
    CardFolder *v = (CardFolder *)tree;
    Found p;
    Error e = find_existing(v, path, &p);

    if (e != OK)
        return e;
    List *f = NULL;
    if (!S_ISDIR(p.stat.st_mode))
        e = S_ISLNK(p.stat.st_mode) ? ERROR_FILE_IS_LINK : ERROR_FILE_NOT_FOLDER;
    else if (!(f = mem_alloc(sizeof *f + strlen(path) + 1)))
        e = ERROR_NO_MEMORY;
    if (e == OK) {
        *f = (List){ .folder.tree = tree, .dir = open_dir(p.folder, p.name) };
        strcpy(f->path, path);
        if (!f->dir) {
            e = explain("list", path, false);
            mem_free(f);
        }
    }
    leave(v, &p);
    if (e != OK)
        return e;

    e = read_names(v, f);
    if (e != OK) {
        close_folder(&f->folder);
        return e;
    }
    if (f->count)
        qsort(f->names, f->count, sizeof *f->names, compare_names);
    drop_repeated(v, f);
    *folder = &f->folder;
    return OK;
}

static Error next_in_folder(Folder *folder, char name[NAME_SIZE], FileInfo *info)
{
    List *f = (List *)folder;
    struct stat s;

    while (f->failed == OK && f->next < f->count) {
        char *next = f->names[f->next++];
        bool found = fstatat(dirfd(f->dir), next, &s, AT_SYMLINK_NOFOLLOW) == 0;

        if (!found && errno != ENOENT) /* what is gone is skipped */
            f->failed = explain("look at", next, false);
        found = found && is_visible(s.st_mode);
        if (found) {
            strcpy(name, next);
            fill_info(&s, info);
            info->id = 0;
        }
        mem_free(next);
        if (found)
            return OK;
    }
    return f->failed;
}

/* ---- Opening it ---- */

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

FileTree *card_folder_open(const char *path, const char **reason)
{
    int fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);

    if (fd < 0) {
        *reason = strerror(errno);
        return NULL;
    }
    /* It lasts as long as the folder is open, however the emulator ends. */
    if (flock(fd, LOCK_EX | LOCK_NB) < 0) {
        *reason = errno == EWOULDBLOCK ? "already in use by another emulator" : strerror(errno);
        close(fd);
        return NULL;
    }
    CardFolder *v = mem_alloc(sizeof *v);
    if (!v) {
        *reason = "not enough memory";
        close(fd);
        return NULL;
    }
    *v = (CardFolder){ .tree.functions = &functions, .fd = fd,
                       .read_only = faccessat(fd, ".", W_OK, AT_EACCESS) < 0 };
    return &v->tree;
}
