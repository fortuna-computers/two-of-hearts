/* posix.1: opening, reading and writing by number. The table of the numbers is in core.1, library/c/descriptors.h. */
#include "posix.h"

#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/uio.h>
#include <unistd.h>

#include "../base2h/folder.h"

/* ---- Opening ---- */

/* Only to read, which gives nothing but the folder itself. */
static int open_folder(const char *path, int flags)
{
    B2hFolder *folder;
    Error e = b2h_folder_open(path, &folder);

    if (e != OK)
        return result_of_folder(e);
    b2h_folder_close(folder);

    int way = flags & O_ACCMODE;

    if ((way != O_RDONLY && way != O_SEARCH) || flags & (O_CREAT | O_TRUNC))
        return failed(EISDIR);
    return descriptor_add_folder(path, flags);
}

static bool is_link(const char *path)
{
    B2hFileInfo info;

    return b2h_file_info(path, &info) == OK && info.type == B2H_LINK;
}

/* The marks that the permissions of a new file ask for. Not what most files have, which costs nothing. */
static bool has_marks(mode_t mode)
{
    return (mode & (S_IWUSR | S_IXUSR)) != S_IWUSR;
}

/* mode: only with O_CREAT. */
static int open_path(const char *path, int flags, mode_t mode)
{
    char full[FOLDER_PATH_SIZE];
    const size_t length = strlen(path);

    if (flags & O_DSYNC) /* and O_SYNC: a write doesn't wait for the card. fsync does */
        return failed(EINVAL);
    if (full_path(path, full) < 0)
        return -1;
    if (flags & O_NOFOLLOW && is_link(full))
        return failed(ELOOP);
    if (length > 0 && path[length - 1] == '/') {
        if (flags & O_CREAT)
            return failed(EISDIR);
        flags |= O_DIRECTORY;
    }
    if (flags & O_DIRECTORY || (flags & O_ACCMODE) == O_SEARCH)
        return open_folder(full, flags);

    mode = mode_of_new(mode);

    const bool gets_marks = flags & O_CREAT && has_marks(mode) && !res2h_exists(full);
    int number = descriptor_open(full, flags);

    if (number < 0)
        return errno == EISDIR ? open_folder(full, flags) : -1;
    if (gets_marks && chmod(full, mode) < 0) { /* who has it open may write all the same */
        const int error = errno;

        descriptor_close(number);
        return failed(error);
    }
    return number;
}

/* The third argument of open. */
static mode_t mode_from(int flags, va_list more)
{
    return flags & O_CREAT ? va_arg(more, mode_t) : 0;
}

PUBLIC int open(const char *path, int flags, ...)
{
    va_list more;

    va_start(more, flags);

    const mode_t mode = mode_from(flags, more);

    va_end(more);
    return open_path(path, flags, mode);
}

PUBLIC int openat(int folder, const char *path, int flags, ...)
{
    va_list more;

    va_start(more, flags);

    const mode_t mode = mode_from(flags, more);

    va_end(more);
    if (folder == AT_FDCWD || *path == '/' || !*path)
        return open_path(path, flags, mode);
    return descriptor_flags(folder) < 0 ? -1 : failed(ENOTSUP);
}

PUBLIC int creat(const char *path, mode_t mode)
{
    return open_path(path, O_WRONLY | O_CREAT | O_TRUNC, mode);
}

PUBLIC int close(int number)
{
    return descriptor_close(number);
}

/* ---- Reading and writing ---- */

PUBLIC ssize_t read(int number, void *to, size_t size)
{
    return size > SSIZE_MAX ? failed(EINVAL) : descriptor_read(number, to, size);
}

PUBLIC ssize_t write(int number, const void *from, size_t size)
{
    return size > SSIZE_MAX ? failed(EINVAL) : descriptor_write(number, from, size);
}

/* The bytes of all the parts. -1, and errno. */
static ssize_t total_size(const struct iovec *parts, int count)
{
    size_t total = 0;

    if (count < 0 || count > IOV_MAX)
        return failed(EINVAL);
    for (int i = 0; i < count; i++) {
        if (parts[i].iov_len > SSIZE_MAX - total)
            return failed(EINVAL);
        total += parts[i].iov_len;
    }
    return (ssize_t)total;
}

/* Both go through one piece of memory, since to the kernel they must be one read or write: what other programs write
 * may not come between the parts, and a second read could wait. */
PUBLIC ssize_t readv(int number, const struct iovec *parts, int count)
{
    ssize_t total = total_size(parts, count);

    if (total <= 0)
        return total < 0 ? -1 : descriptor_read(number, NULL, 0);

    char *all = malloc((size_t)total);

    if (!all)
        return -1;

    ssize_t got = descriptor_read(number, all, (size_t)total);
    const char *from = all;

    for (ssize_t left = got; left > 0; parts++) {
        size_t size = parts->iov_len < (size_t)left ? parts->iov_len : (size_t)left;

        memcpy(parts->iov_base, from, size);
        from += size;
        left -= (ssize_t)size;
    }
    free(all);
    return got;
}

PUBLIC ssize_t writev(int number, const struct iovec *parts, int count)
{
    ssize_t total = total_size(parts, count);

    if (total <= 0)
        return total < 0 ? -1 : descriptor_write(number, NULL, 0);

    char *all = malloc((size_t)total), *to = all;

    if (!all)
        return -1;
    for (int i = 0; i < count; i++) {
        memcpy(to, parts[i].iov_base, parts[i].iov_len);
        to += parts[i].iov_len;
    }

    ssize_t written = descriptor_write(number, all, (size_t)total);

    free(all);
    return written;
}

PUBLIC off_t lseek(int number, off_t distance, int whence)
{
    return descriptor_move(number, distance, whence);
}

/* ---- The file itself ---- */

PUBLIC int ftruncate(int number, off_t size)
{
    int flags = descriptor_flags(number);

    if (flags < 0)
        return -1;

    Stream *stream = descriptor_stream(number);
    Block *file;

    if (!stream || size < 0 || (flags & O_ACCMODE) == O_RDONLY)
        return failed(EINVAL);

    Error e = res2h_block_from_stream(stream, &file);

    if (e == OK) {
        e = res2h_block_resize(file, (uint64_t)size);

        Error closed = res2h_block_close(file);

        if (e == OK)
            e = closed;
    }
    return e == ERROR_FILE_READ_ONLY ? failed(EINVAL) : result_of(e); /* given by the parent, only to read */
}

PUBLIC int fsync(int number)
{
    Stream *stream = descriptor_stream(number);

    if (!stream)
        return errno == EISDIR ? 0 : -1; /* what is done to a folder is saved at once */
    if (!descriptor_is_file(number))
        return failed(EINVAL);
    return result_of(res2h_flush(HANDLE(stream), NULL));
}

PUBLIC int fdatasync(int number)
{
    return fsync(number);
}

/* ---- The numbers ---- */

PUBLIC int dup(int number)
{
    return descriptor_share(number, -1, 0);
}

PUBLIC int dup2(int from, int to)
{
    return to < 0 ? failed(EBADF) : descriptor_share(from, to, 0);
}

PUBLIC int dup3(int from, int to, int flags)
{
    if (from == to || flags & ~O_CLOEXEC)
        return failed(EINVAL);
    return dup2(from, to) < 0 || descriptor_add_flags(to, flags) < 0 ? -1 : to;
}

static int duplicate_from(int number, int lowest, int flags)
{
    if (lowest < 0)
        return failed(descriptor_flags(number) < 0 ? EBADF : EINVAL);

    int other = descriptor_share(number, -1, lowest);

    return other < 0 || descriptor_add_flags(other, flags) < 0 ? -1 : other;
}

PUBLIC int fcntl(int number, int command, ...)
{
    const int kept = O_APPEND | O_NONBLOCK;
    int flags = descriptor_flags(number), value = 0;

    if (flags < 0)
        return -1;
    if (command == F_DUPFD || command == F_DUPFD_CLOEXEC || command == F_SETFD || command == F_SETFL) {
        va_list more;

        va_start(more, command);
        value = va_arg(more, int);
        va_end(more);
    }
    switch (command) {
    case F_DUPFD: return duplicate_from(number, value, 0);
    case F_DUPFD_CLOEXEC: return duplicate_from(number, value, O_CLOEXEC);
    case F_GETFD: return flags & O_CLOEXEC ? FD_CLOEXEC : 0;
    case F_SETFD: return descriptor_set_flags(number, (flags & kept) | (value & FD_CLOEXEC ? O_CLOEXEC : 0));
    case F_GETFL: return flags & (O_ACCMODE | kept);
    case F_SETFL: return descriptor_set_flags(number, (flags & O_CLOEXEC) | (value & kept));
    default: return failed(EINVAL); /* locks too, until 8.3.2 */
    }
}
