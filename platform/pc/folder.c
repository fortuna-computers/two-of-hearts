#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include "pc.h"

static char folder[PATH_MAX - 64]; /* leaves room for the names of the files in it */

static _Noreturn void fail(const char *path, const char *action)
{
    fprintf(stderr, "cannot %s %s: %s\n", action, path, strerror(errno));
    exit(1);
}

static void choose(const char *path)
{
    const char *home = getenv("HOME");
    int length;

    if (path) {
        length = snprintf(folder, sizeof folder, "%s", path);
    } else if (home) {
        length = snprintf(folder, sizeof folder, "%s/.two-of-hearts", home);
    } else {
        fprintf(stderr, "HOME isn't set: choose a folder with --dir\n");
        exit(1);
    }
    if ((size_t)length >= sizeof folder) {
        errno = ENAMETOOLONG;
        fail(path ? path : home, "use");
    }
}

static _Noreturn void fail_in_use(int fd)
{
    char owner[32];
    ssize_t n = read(fd, owner, sizeof owner - 1);

    owner[n > 0 ? n : 0] = '\0';
    owner[strcspn(owner, "\n")] = '\0';
    /* Empty if the other one hasn't written its number yet. */
    fprintf(stderr, "%s is already in use by %s%s\n", folder,
            owner[0] ? "process " : "another process", owner);
    exit(1);
}

void folder_open(const char *path)
{
    char lock_path[PATH_MAX];

    choose(path);
    if (mkdir(folder, 0700) < 0 && errno != EEXIST)
        fail(folder, "create");

    /* The lock lasts as long as the file is open: until the program ends, however it ends,
     * or runs itself again to restart. */
    snprintf(lock_path, sizeof lock_path, "%s/lock", folder);
    int fd = open(lock_path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0)
        fail(lock_path, "open");
    if (flock(fd, LOCK_EX | LOCK_NB) < 0) {
        if (errno == EWOULDBLOCK)
            fail_in_use(fd);
        fail(lock_path, "lock");
    }
    if (ftruncate(fd, 0) < 0 || dprintf(fd, "%d\n", (int)getpid()) < 0)
        fail(lock_path, "write");
}

const char *folder_path(void)
{
    return folder;
}

/* ---- Files that survive a power cut ---- */

/* Closes it in every case, keeping the errno of what failed first. */
static bool finish(int fd, bool good)
{
    int error = errno;

    if (good && fsync(fd) < 0) {
        good = false;
        error = errno;
    }
    close(fd);
    errno = error;
    return good;
}

bool folder_sync(const char *path)
{
    int fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);

    return fd >= 0 && finish(fd, true);
}

static bool write_whole(int fd, const void *from, size_t size)
{
    const char *p = from;

    while (size > 0) {
        ssize_t n = write(fd, p, size);

        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0)
            return false;
        p += n;
        size -= (size_t)n;
    }
    return true;
}

bool file_save(const char *path, const void *from, size_t size)
{
    char parent[PATH_MAX], unfinished[PATH_MAX];
    int parent_length = (int)(strrchr(path, '/') - path);

    if (snprintf(parent, sizeof parent, "%.*s", parent_length, path) >= (int)sizeof parent ||
        snprintf(unfinished, sizeof unfinished, "%.*s/.new", parent_length, path) >=
            (int)sizeof unfinished) {
        errno = ENAMETOOLONG;
        return false;
    }
    int fd = open(unfinished, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0)
        return false;
    if (!finish(fd, write_whole(fd, from, size)) || rename(unfinished, path) < 0) {
        int error = errno;

        unlink(unfinished);
        errno = error;
        return false;
    }
    return folder_sync(parent);
}
