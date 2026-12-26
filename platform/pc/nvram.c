/* The emulator's NVRAM: the folder "nvram" in the emulator's, with one file for each value. The
 * files may be read and deleted by hand at any time, so nothing about them is kept in memory. */
#include "devices/nvram.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "log.h"
#include "pc.h"
#include "platform.h"

/* So that a full one can be tested. Each value takes a little more than its size, as on the
 * Nano. */
#define NVRAM_SIZE (16 * 1024)
#define VALUE_EXTRA 32

/* Every byte of a value's name may take three in its file's. */
#define FILE_NAME_SIZE (3 * NVRAM_NAME_MAX + 1)

static Lock nvram_lock; /* covers the folder */

/* ---- Names ---- */

static bool is_plain(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '_' || c == '-';
}

/* The other bytes become %XX, so that no name is a path, nor file_save's ".new". False if the
 * name's size is wrong. */
static bool make_file_name(char file_name[FILE_NAME_SIZE], const char *name)
{
    size_t length = strnlen(name, NVRAM_NAME_MAX + 1);

    if (length < 1 || length > NVRAM_NAME_MAX)
        return false;
    for (; *name; name++) {
        if (is_plain(*name))
            *file_name++ = *name;
        else
            file_name += sprintf(file_name, "%%%02X", (unsigned char)*name);
    }
    *file_name = '\0';
    return true;
}

static void folder_name(char *path, size_t size)
{
    snprintf(path, size, "%s/nvram", folder_path());
}

static void value_path(char *path, size_t size, const char *file_name)
{
    snprintf(path, size, "%s/nvram/%s", folder_path(), file_name);
}

/* For what Linux refuses, with its reason in errno. */
static Error fail(const char *action, const char *file_name)
{
    log_error("nvram", "cannot %s %s: %s", action, file_name, strerror(errno));
    return ERROR_NO_ANSWER;
}

/* ---- The calls. The static ones before them run with the lock held ---- */

static Error read_value(int fd, const char *file_name, void *to, size_t size, size_t *got)
{
    struct stat s;

    if (fstat(fd, &s) < 0)
        return fail("read", file_name);
    if (s.st_size == 0)
        return ERROR_NVRAM_NO_VALUE;
    *got = (size_t)s.st_size;
    if (*got > size)
        return ERROR_BAD_REQUEST;
    ssize_t n = pread(fd, to, *got, 0);
    if (n >= 0 && (size_t)n < *got)
        errno = EIO; /* cut at this very moment */
    return n == s.st_size ? OK : fail("read", file_name);
}

static Error get(Device *d, const char *name, void *to, size_t size, size_t *got)
{
    char file_name[FILE_NAME_SIZE], path[PATH_MAX];
    Error e;

    (void)d;
    if (!make_file_name(file_name, name))
        return ERROR_BAD_REQUEST;
    value_path(path, sizeof path, file_name);

    lock(&nvram_lock);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        e = read_value(fd, file_name, to, size, got);
        close(fd);
    } else {
        e = errno == ENOENT ? ERROR_NVRAM_NO_VALUE : fail("read", file_name);
    }
    unlock(&nvram_lock);
    return e;
}

/* What all values but this one take. False: errno says why. */
static bool count_others(const char *file_name, size_t *total)
{
    char path[PATH_MAX];
    const struct dirent *entry;
    struct stat s;

    folder_name(path, sizeof path);
    DIR *folder = opendir(path);
    if (!folder)
        return false;
    *total = 0;
    while (errno = 0, (entry = readdir(folder)) != NULL) {
        if (strcmp(entry->d_name, file_name) == 0 || strcmp(entry->d_name, ".new") == 0)
            continue;
        /* One that can't be examined was deleted by hand just now. */
        if (fstatat(dirfd(folder), entry->d_name, &s, 0) == 0 && S_ISREG(s.st_mode))
            *total += (size_t)s.st_size + VALUE_EXTRA;
    }
    int error = errno;
    closedir(folder);
    errno = error;
    return error == 0;
}

static Error save_value(const char *file_name, const void *from, size_t size)
{
    char path[PATH_MAX];
    size_t others;

    if (!count_others(file_name, &others))
        return fail("save", file_name);
    if (others + size + VALUE_EXTRA > NVRAM_SIZE)
        return ERROR_NVRAM_FULL;
    value_path(path, sizeof path, file_name);
    if (file_save(path, from, size))
        return OK;
    return errno == ENOSPC || errno == EDQUOT ? ERROR_NVRAM_FULL : fail("save", file_name);
}

static Error set(Device *d, const char *name, const void *from, size_t size)
{
    char file_name[FILE_NAME_SIZE];

    (void)d;
    if (!make_file_name(file_name, name) || size < 1 || size > NVRAM_VALUE_MAX)
        return ERROR_BAD_REQUEST;
    lock(&nvram_lock);
    Error e = save_value(file_name, from, size);
    unlock(&nvram_lock);
    return e;
}

static Error remove_value(Device *d, const char *name)
{
    char file_name[FILE_NAME_SIZE], path[PATH_MAX], folder[PATH_MAX];
    Error e = OK;

    (void)d;
    if (!make_file_name(file_name, name))
        return ERROR_BAD_REQUEST;
    value_path(path, sizeof path, file_name);
    folder_name(folder, sizeof folder);

    lock(&nvram_lock);
    if (unlink(path) < 0)
        e = errno == ENOENT ? ERROR_NVRAM_NO_VALUE : fail("remove", file_name);
    else if (!folder_sync(folder))
        e = fail("remove", file_name);
    unlock(&nvram_lock);
    return e;
}

/* ---- Start and stop ---- */

void nvram_init(void)
{
    lock_init(&nvram_lock);
}

static bool create_folder(const char *path)
{
    struct stat s;

    if (mkdir(path, 0700) == 0)
        return folder_sync(folder_path()); /* or a power cut could take it, with its values */
    if (errno != EEXIST || stat(path, &s) < 0)
        return false;
    errno = ENOTDIR;
    return S_ISDIR(s.st_mode);
}

static Error start(void)
{
    char path[PATH_MAX];

    folder_name(path, sizeof path);
    if (!create_folder(path)) {
        log_error("nvram", "cannot create %s: %s", path, strerror(errno));
        return ERROR_NO_ANSWER;
    }
    return device_add(&nvram_driver.common, "PC NVRAM", NULL) ? OK : ERROR_NO_MEMORY;
}

static void stop(void) {} /* nothing runs by itself, and all is saved */

NvramDriver nvram_driver = {
    .common = { .part = { .name = "nvram" }, .type = DEVICE_NVRAM, .start = start, .stop = stop },
    .get = get,
    .set = set,
    .remove = remove_value,
};
