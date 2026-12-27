/* The image of /rom, a file made by scripts/make-rom.py. */
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "log.h"
#include "pc.h"
#include "platform.h"

/* It stays open, so that a new image, which takes the file's name, doesn't change this one. */
static int file = -1; /* or -1: there is none */
static size_t file_size;

/* NULL, or why it can't be used. */
static const char *open_image(const char *path)
{
    struct stat s;
    const char *reason = NULL;
    /* O_NONBLOCK: opening a FIFO would wait for whoever writes to it. */
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);

    if (fd < 0)
        return strerror(errno);
    if (fstat(fd, &s) < 0)
        reason = strerror(errno);
    else if (!S_ISREG(s.st_mode))
        reason = "not an ordinary file";
    if (reason) {
        close(fd);
        return reason;
    }
    file = fd;
    file_size = (size_t)s.st_size;
    return NULL;
}

/* rom.img, in the folder of the running program. False if the path is too long. */
static bool usual_path(char *path, size_t size)
{
    static const char name[] = "rom.img";
    ssize_t length = readlink("/proc/self/exe", path, size);

    if (length <= 0 || (size_t)length == size)
        return false;
    while (length > 0 && path[length - 1] != '/')
        length--;
    if ((size_t)length + sizeof name > size)
        return false;
    memcpy(path + length, name, sizeof name);
    return true;
}

void rom_image_open(const char *path)
{
    char usual[PATH_MAX];
    const char *reason;

    if (path) {
        reason = open_image(path);
        if (reason) {
            fprintf(stderr, "cannot use %s as the image of /rom: %s\n", path, reason);
            exit(1);
        }
    } else if (usual_path(usual, sizeof usual) && access(usual, F_OK) == 0) {
        reason = open_image(usual);
        if (reason)
            log_error("rom", "cannot use %s: %s", usual, reason);
    }
}

Error platform_rom_read(size_t offset, void *to, size_t size)
{
    char *next = to;

    if (file < 0)
        return ERROR_GONE;
    if (offset > file_size || size > file_size - offset)
        return ERROR_BAD_REQUEST;
    while (size > 0) {
        ssize_t got = pread(file, next, size, (off_t)offset);

        if (got < 0 && errno == EINTR)
            continue;
        if (got <= 0) /* 0: somebody cut the file */
            return ERROR_NO_ANSWER;
        next += got;
        offset += (size_t)got;
        size -= (size_t)got;
    }
    return OK;
}
