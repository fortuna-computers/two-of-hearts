/* posix.1: opening, reading and writing by number. The table of the numbers is in core.1, library/c/descriptors.h. */
#include "threads.h"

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
    Thing *thing = find_thing(path, false);
    const bool result = thing && thing->info.type == B2H_LINK;

    free(thing);
    return result;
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

    pthread_testcancel();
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

    cancel_point_begin(); /* a named pipe waits for its other side */

    const int number = (int)cancel_point_end(descriptor_open(full, flags));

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

    char *full = path_at(folder, path);

    if (!full)
        return -1;

    const int number = open_path(full, flags, mode), error = errno;

    free(full);
    errno = error;
    return number;
}

PUBLIC int creat(const char *path, mode_t mode)
{
    return open_path(path, O_WRONLY | O_CREAT | O_TRUNC, mode);
}

PUBLIC int close(int number)
{
    pthread_testcancel();
    return descriptor_close(number);
}

PUBLIC int posix_close(int number, int flags)
{
    (void)flags;
    return close(number);
}

/* ---- Reading and writing ---- */

PUBLIC ssize_t read(int number, void *to, size_t size)
{
    cancel_point_begin();
    return cancel_point_end(size > SSIZE_MAX ? failed(EINVAL) : descriptor_read(number, to, size));
}

PUBLIC ssize_t write(int number, const void *from, size_t size)
{
    cancel_point_begin();
    return cancel_point_end(size > SSIZE_MAX ? failed(EINVAL) : descriptor_write(number, from, size));
}

ssize_t parts_size(const struct iovec *parts, int count)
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

char *parts_join(const struct iovec *parts, int count, size_t total)
{
    char *all = malloc(total), *to = all;

    for (int i = 0; all && i < count; i++) {
        memcpy(to, parts[i].iov_base, parts[i].iov_len);
        to += parts[i].iov_len;
    }
    return all;
}

void parts_fill(const struct iovec *parts, const char *from, size_t size)
{
    for (; size > 0; parts++) {
        const size_t part = parts->iov_len < size ? parts->iov_len : size;

        memcpy(parts->iov_base, from, part);
        from += part;
        size -= part;
    }
}

/* Both go through one piece of memory, since to the kernel they must be one read or write: what other programs write
 * may not come between the parts, and a second read could wait. */
static ssize_t read_parts(int number, const struct iovec *parts, int count)
{
    ssize_t total = parts_size(parts, count);

    if (total <= 0)
        return total < 0 ? -1 : descriptor_read(number, NULL, 0);

    char *all = malloc((size_t)total);

    if (!all)
        return -1;

    ssize_t got = descriptor_read(number, all, (size_t)total);

    if (got > 0)
        parts_fill(parts, all, (size_t)got);
    free(all);
    return got;
}

PUBLIC ssize_t readv(int number, const struct iovec *parts, int count)
{
    cancel_point_begin();
    return cancel_point_end(read_parts(number, parts, count));
}

static ssize_t write_parts(int number, const struct iovec *parts, int count)
{
    ssize_t total = parts_size(parts, count);

    if (total <= 0)
        return total < 0 ? -1 : descriptor_write(number, NULL, 0);

    char *all = parts_join(parts, count, (size_t)total);

    if (!all)
        return -1;

    ssize_t written = descriptor_write(number, all, (size_t)total);

    free(all);
    return written;
}

PUBLIC ssize_t writev(int number, const struct iovec *parts, int count)
{
    cancel_point_begin();
    return cancel_point_end(write_parts(number, parts, count));
}

PUBLIC off_t lseek(int number, off_t distance, int whence)
{
    return descriptor_move(number, distance, whence);
}

/* The file itself, whose position stays. wrong: the way in which it may not be opened. 0, or -1 and errno. */
static int open_block(int number, int wrong, Block **file)
{
    const int flags = descriptor_flags(number);

    if (flags < 0)
        return -1;

    Stream *stream = descriptor_stream(number);

    if (stream ? !descriptor_is_file(number) : errno == ENOTCONN)
        return failed(ESPIPE);
    if ((flags & O_ACCMODE) == wrong)
        return failed(EBADF);
    return stream ? result_of(res2h_block_from_stream(stream, file)) : failed(EISDIR);
}

PUBLIC ssize_t pread(int number, void *to, size_t size, off_t position)
{
    Block *file;
    size_t got;

    pthread_testcancel();
    if (size > SSIZE_MAX || position < 0)
        return failed(EINVAL);
    if (open_block(number, O_WRONLY, &file) < 0)
        return -1;

    const Error e = res2h_block_read(file, (uint64_t)position, to, size, &got);

    res2h_block_close(file);
    return e == OK ? (ssize_t)got : result_of(e);
}

/* With O_APPEND it writes at the end, as in Linux. */
PUBLIC ssize_t pwrite(int number, const void *from, size_t size, off_t position)
{
    Block *file;
    size_t written;

    pthread_testcancel();
    if (size > SSIZE_MAX || position < 0)
        return failed(EINVAL);
    if (open_block(number, O_RDONLY, &file) < 0)
        return -1;

    const uint64_t at = descriptor_flags(number) & O_APPEND ? AT_END : (uint64_t)position;
    Error e = res2h_block_write(file, at, from, size, &written);
    const Error closed = res2h_block_close(file);

    if (e == OK)
        e = closed;
    if (e == ERROR_FILE_READ_ONLY) /* given by the parent, only to read */
        return failed(EBADF);
    return e == OK || written > 0 ? (ssize_t)written : result_of(e);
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

/* This and the next give the error, and leave errno. */
PUBLIC int posix_fallocate(int number, off_t position, off_t size)
{
    const int before = errno;
    Block *file;
    uint64_t now = 0;

    if (open_block(number, O_RDONLY, &file) < 0) {
        const int error = errno;

        errno = before;
        return error;
    }

    Error e = position < 0 || size <= 0 ? ERROR_BAD_REQUEST : res2h_block_size(file, &now);

    if (e == OK && position > INT64_MAX - size)
        e = ERROR_FILE_TOO_BIG;
    if (e == OK && (uint64_t)(position + size) > now)
        e = res2h_block_resize(file, (uint64_t)(position + size));

    const Error closed = res2h_block_close(file);

    return error_to_errno(e == OK ? closed : e);
}

/* There is nothing to prepare. */
PUBLIC int posix_fadvise(int number, off_t position, off_t size, int advice)
{
    const int before = errno;
    const bool is_open = descriptor_flags(number) >= 0;

    (void)position;
    (void)size;
    (void)advice;
    errno = before;
    return is_open ? 0 : EBADF;
}

static int save(int number)
{
    Stream *stream = descriptor_stream(number);

    if (!stream)
        return errno == EISDIR ? 0 : errno == ENOTCONN ? failed(EINVAL) : -1; /* a folder's changes are saved at once */
    if (!descriptor_is_file(number))
        return failed(EINVAL);
    return result_of(res2h_flush(HANDLE(stream), NULL));
}

PUBLIC int fsync(int number)
{
    pthread_testcancel();
    return save(number);
}

PUBLIC int fdatasync(int number)
{
    return fsync(number);
}

/* Only what this program has open. Another program's is its own to save. */
PUBLIC void sync(void)
{
    const int before = errno;

    for (int number = descriptor_next(0); number >= 0; number = descriptor_next(number + 1))
        save(number);
    errno = before;
}

PUBLIC int syncfs(int number)
{
    if (descriptor_flags(number) < 0)
        return -1;
    sync();
    return 0;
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
    default: return failed(EINVAL); /* locks too, until 8.3.3 */
    }
}
