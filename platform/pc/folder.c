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
