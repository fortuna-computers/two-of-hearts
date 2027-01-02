/* The rest of the files of posix.1, compared with Linux (posix-compare.h): the functions with `at`, dates, owners, free
 * space, pread, and the like. Without arguments: all that is compared. With a letter: what only we have.
 * test/kernel/posix-more.c starts it. */
#ifndef ON_LINUX
#include "posix-more-files-linux.h"
#define ITSELF "/tmp/posix-more-files.prog"
#endif
#include "posix-compare.h"
#include "posix-children.h"

#include <limits.h>
#include <sys/statfs.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <time.h>
#include <utime.h>

#ifdef ON_LINUX
#define ME getuid()
#define MY_GROUP getgid()
#else
#define ME 1000
#define MY_GROUP 1000
#endif

#define SAY_TEXT(call) say(__LINE__, NULL, "%s: %s", #call, call)

static void make_file(const char *path, const char *text)
{
    make_text(path, text, 0644);
}

/* What two systems can agree on. */
static const char *described(int result, const struct stat *is)
{
    static char text[60];

    if (result < 0)
        return error_name();
    snprintf(text, sizeof text, "%s %o", S_ISREG(is->st_mode) ? "file" : S_ISDIR(is->st_mode) ? "folder"
             : S_ISLNK(is->st_mode) ? "link" : S_ISCHR(is->st_mode) ? "device" : "something else", is->st_mode & 07777);
    return text;
}

static const char *stat_at(int folder, const char *path, int flags)
{
    struct stat is;

    return described(fstatat(folder, path, &is, flags), &is);
}

static const char *link_at(int folder, const char *path)
{
    static char text[100];
    const ssize_t size = readlinkat(folder, path, text, sizeof text - 1);

    if (size < 0)
        return error_name();
    text[size] = '\0';
    return text;
}

/* ---- From an open folder ---- */

static void from_folders(void)
{
    const int closed = 700;
    char full[100];
    int folder, file, other, by_link;

    MUST(mkdir("folder", 0755) == 0 && mkdir("folder/deep", 0755) == 0 && symlink("folder", "to-folder") == 0);
    make_file("folder/file", "hello");
    make_file("outside", "abc");
    MUST(symlink("file", "folder/link") == 0 && symlink("nothing", "folder/to-nothing") == 0);
    snprintf(full, sizeof full, "%s/outside", compare_folder);
    CALL(folder = open("folder", O_RDONLY | O_DIRECTORY));
    CALL(by_link = open("to-folder", O_RDONLY));
    CALL(file = open("outside", O_RDONLY));

    SAY_TEXT(stat_at(folder, "file", 0));
    SAY_TEXT(stat_at(folder, "./deep/../file", 0));
    SAY_TEXT(stat_at(folder, "../outside", 0));
    SAY_TEXT(stat_at(folder, ".", 0));
    SAY_TEXT(stat_at(folder, "deep/", 0));
    SAY_TEXT(stat_at(folder, "file/", 0));
    SAY_TEXT(stat_at(folder, "none", 0));
    SAY_TEXT(stat_at(folder, "", 0));
    SAY_TEXT(stat_at(folder, "link", 0));
    SAY_TEXT(stat_at(folder, "link", AT_SYMLINK_NOFOLLOW));
    SAY_TEXT(stat_at(folder, "to-nothing", 0));
    SAY_TEXT(stat_at(folder, "to-nothing", AT_SYMLINK_NOFOLLOW));
    SAY_TEXT(stat_at(folder, "file", 0x10000));
    SAY_TEXT(stat_at(folder, "", AT_EMPTY_PATH));
    SAY_TEXT(stat_at(file, "", AT_EMPTY_PATH));
    SAY_TEXT(stat_at(AT_FDCWD, "", AT_EMPTY_PATH));
    SAY_TEXT(stat_at(folder, "file", AT_EMPTY_PATH));
    SAY_TEXT(stat_at(closed, "", AT_EMPTY_PATH));
    SAY_TEXT(stat_at(by_link, "file", 0));
    SAY_TEXT(stat_at(AT_FDCWD, "outside", 0));
    SAY_TEXT(stat_at(closed, "outside", 0));
    SAY_TEXT(stat_at(-1, "outside", 0));
    SAY_TEXT(stat_at(file, "outside", 0));
    SAY_TEXT(stat_at(closed, full, 0));
    SAY_TEXT(stat_at(file, full, 0));
    SAY_TEXT(stat_at(closed, "", 0));

    CALL(other = openat(folder, "file", O_RDONLY));
    CALL(close(other));
    CALL(other = openat(by_link, "new", O_WRONLY | O_CREAT | O_EXCL, 0755));
    CALL(close(other));
    SAY_TEXT(stat_at(folder, "new", 0));
    CALL(openat(folder, "new", O_WRONLY | O_CREAT | O_EXCL, 0755));
    CALL(other = openat(folder, "deep", O_RDONLY | O_DIRECTORY));
    SAY_TEXT(stat_at(other, "../file", 0));
    CALL(close(other));
    CALL(openat(folder, "none", O_RDONLY));
    CALL(openat(folder, "", O_RDONLY));
    CALL(openat(folder, "file/", O_RDONLY));
    CALL(openat(folder, "link", O_RDONLY | O_NOFOLLOW));
    CALL(openat(closed, "file", O_RDONLY));
    CALL(openat(file, "file", O_RDONLY));
    CALL(other = openat(closed, full, O_RDONLY));
    CALL(close(other));

    CALL(faccessat(folder, "file", R_OK | W_OK, 0));
    CALL(faccessat(folder, "file", X_OK, 0));
    CALL(faccessat(folder, "file", X_OK, AT_EACCESS));
    CALL(faccessat(folder, "new", X_OK, AT_EACCESS));
    CALL(faccessat(folder, "none", F_OK, 0));
    CALL(faccessat(folder, "to-nothing", F_OK, 0));
    CALL(faccessat(folder, "to-nothing", F_OK, AT_SYMLINK_NOFOLLOW));
    CALL(faccessat(folder, "link", X_OK, 0));
    CALL(faccessat(folder, "file", 8, 0));
    CALL(faccessat(folder, "file", F_OK, 0x10000));
    CALL(faccessat(closed, "file", F_OK, 0));
    CALL(faccessat(file, "file", F_OK, 0));
    CALL(faccessat(AT_FDCWD, "outside", F_OK, 0));
    CALL(eaccess("outside", R_OK | W_OK));
    CALL(euidaccess("outside", X_OK));
    CALL(euidaccess("none", F_OK));

    CALL(fchmodat(folder, "file", 0755, 0));
    SAY_TEXT(stat_at(folder, "file", 0));
    CALL(fchmodat(folder, "link", 0444, 0));
    SAY_TEXT(stat_at(folder, "file", 0));
    CALL(fchmodat(folder, "file", 0644, AT_SYMLINK_NOFOLLOW));
    SAY_TEXT(stat_at(folder, "file", 0));
    CALL(fchmodat(folder, "link", 0444, AT_SYMLINK_NOFOLLOW));
    SAY_TEXT(stat_at(folder, "file", 0));
    CALL(fchmodat(folder, "none", 0644, 0));
    CALL(fchmodat(folder, "file", 0644, 0x10000));
    CALL(fchmodat(closed, "file", 0644, 0));
    CALL(fchmodat(file, "file", 0644, 0));
    CALL(lchmod("outside", 0444));
    CALL(lchmod("to-folder", 0755));
    CALL(lchmod("outside", 0644));
    SAY_TEXT(stat_at(AT_FDCWD, "outside", 0));

    CALL(mkdirat(folder, "made", 0755));
    CALL(mkdirat(folder, "made/", 0755));
    CALL(mkdirat(folder, "made/inside/", 0555));
    SAY_TEXT(stat_at(folder, "made/inside", 0));
    CALL(mkdirat(folder, "none/x", 0755));
    CALL(mkdirat(folder, "", 0755));
    CALL(mkdirat(closed, "x", 0755));
    CALL(mkdirat(file, "x", 0755));

    CALL(symlinkat("file", folder, "second"));
    CALL(symlinkat("file", folder, "second"));
    CALL(symlinkat("", folder, "third"));
    CALL(symlinkat("x", closed, "third"));
    CALL(symlinkat("x", file, "third"));
    SAY_TEXT(link_at(folder, "second"));
    SAY_TEXT(link_at(folder, "file"));
    SAY_TEXT(link_at(folder, "none"));
    SAY_TEXT(link_at(closed, "second"));
    SAY_TEXT(link_at(file, "second"));
    SAY_TEXT(link_at(AT_FDCWD, "to-folder"));
    /* A file has one name here. */
    CALL_OURS("-1 EPERM", linkat(folder, "file", folder, "other", 0));
    unlinkat(folder, "other", 0);

    CALL(renameat(folder, "second", AT_FDCWD, "moved"));
    SAY_TEXT(link_at(AT_FDCWD, "moved"));
    CALL(renameat(AT_FDCWD, "moved", folder, "deep/back"));
    SAY_TEXT(link_at(folder, "deep/back"));
    CALL(renameat(folder, "none", folder, "x"));
    CALL(renameat(closed, "file", folder, "x"));
    CALL(renameat(folder, "file", closed, "x"));
    CALL(renameat(file, "file", folder, "x"));
    CALL(renameat(folder, "file", file, "x"));
    CALL(renameat(folder, "deep", folder, "made"));

    CALL(unlinkat(folder, "deep/back", 0));
    CALL(unlinkat(folder, "made", 0));
    CALL(unlinkat(folder, "file", AT_REMOVEDIR));
    CALL(unlinkat(folder, "made", AT_REMOVEDIR));
    CALL(unlinkat(folder, "made/inside/.", AT_REMOVEDIR));
    CALL(unlinkat(folder, "made/inside", AT_REMOVEDIR));
    CALL(unlinkat(folder, "made/", AT_REMOVEDIR));
    CALL(unlinkat(folder, "none", 0));
    CALL(unlinkat(folder, "", 0));
    CALL(unlinkat(folder, "file", 0x10000));
    CALL(unlinkat(closed, "file", 0));
    CALL(unlinkat(file, "file", 0));
    for (const char *name = "link\0to-nothing\0new\0file\0"; *name; name += strlen(name) + 1)
        MUST(unlinkat(by_link, name, 0) == 0);
    CALL(unlinkat(folder, "deep", AT_REMOVEDIR));

    /* The open folder is only its path, which isn't there any more. */
    make_file("folder/file", "");
    MUST(rename("folder", "renamed") == 0);
    say(__LINE__, "ENOENT", "%s", stat_at(folder, "file", 0));
    MUST(close(folder) == 0 && close(by_link) == 0 && close(file) == 0);
    MUST(unlink("renamed/file") == 0 && rmdir("renamed") == 0 && unlink("to-folder") == 0 && unlink("outside") == 0);
}

/* ---- Dates ---- */

static const char *date_of(const char *path)
{
    static char text[60];
    struct stat is;

    if (lstat(path, &is) < 0)
        return error_name();
    snprintf(text, sizeof text, "%lld.%09ld", (long long)is.st_mtim.tv_sec, (long)is.st_mtim.tv_nsec);
    return text;
}

static bool is_now(const char *path)
{
    struct stat is;
    time_t now = time(NULL);

    MUST(stat(path, &is) == 0);
    return is.st_mtime >= now - 10 && is.st_mtime <= now + 1;
}

#define AT(seconds, nanoseconds) { .tv_sec = seconds, .tv_nsec = nanoseconds }

static void dates(void)
{
    static const struct timespec both[2] = { AT(1000000000, 5000), AT(1234567890, 123456000) };
    static const struct timespec early[2] = { AT(0, 0), AT(-100, 250000000) };
    static const struct timespec other[2] = { AT(1, 0), AT(1600000000, 0) };
    static const struct timespec only_read[2] = { AT(1500000000, 0), AT(77, UTIME_OMIT) };
    static const struct timespec only_changed[2] = { AT(5, UTIME_OMIT), AT(951782400, 0) }; /* 2000-02-29 */
    static const struct timespec none[2] = { AT(0, UTIME_OMIT), AT(0, UTIME_OMIT) };
    static const struct timespec now[2] = { AT(0, UTIME_OMIT), AT(0, UTIME_NOW) };
    static const struct timespec wrong[2] = { AT(0, 0), AT(0, 1000000000) };
    static const struct timespec wrong_read[2] = { AT(0, -1), AT(0, 0) };
    static const struct timeval old_form[2] = { { 11, 22 }, { 333333333, 444444 } };
    static const struct timeval old_wrong[2] = { { 0, 0 }, { 0, 1000000 } };
    static const struct utimbuf oldest = { .actime = 9, .modtime = 1111111111 };
    int folder, file, device, ends[2];
    struct stat is;

    MUST(mkdir("folder", 0755) == 0 && symlink("file", "link") == 0);
    make_file("file", "hello");
    CALL(folder = open(".", O_RDONLY));
    CALL(file = open("file", O_RDONLY));

    CALL(utimensat(folder, "file", both, 0));
    SAY_TEXT(date_of("file"));
    MUST(stat("file", &is) == 0);
    /* There is one date, when it was changed. */
    SAY_OURS("1234567890.123456000", "%lld.%09ld", (long long)is.st_atim.tv_sec, (long)is.st_atim.tv_nsec);
    CALL(utimensat(AT_FDCWD, "file", early, 0));
    SAY_TEXT(date_of("file"));
    CALL(utimensat(AT_FDCWD, "file", only_read, 0));
    SAY_TEXT(date_of("file"));
    CALL(utimensat(AT_FDCWD, "file", only_changed, 0));
    SAY_TEXT(date_of("file"));
    CALL(utimensat(AT_FDCWD, "file", none, 0));
    SAY_TEXT(date_of("file"));
    CALL(utimensat(AT_FDCWD, "no file", none, 0));
    CALL(utimensat(AT_FDCWD, "file", now, 0));
    SAY("%d", is_now("file"));
    CALL(utimensat(AT_FDCWD, "file", both, 0));
    CALL(utimensat(AT_FDCWD, "file", NULL, 0));
    SAY("%d", is_now("file"));

    CALL(utimensat(AT_FDCWD, "link", both, 0));
    SAY_TEXT(date_of("file"));
    CALL(utimensat(AT_FDCWD, "link", other, AT_SYMLINK_NOFOLLOW));
    SAY_TEXT(date_of("link"));
    SAY_TEXT(date_of("file"));
    CALL(utimensat(AT_FDCWD, "folder", both, 0));
    SAY_TEXT(date_of("folder"));
    CALL(utimensat(AT_FDCWD, "folder/", other, 0));
    SAY_TEXT(date_of("folder"));

    CALL(utimensat(AT_FDCWD, "file", wrong, 0));
    CALL(utimensat(AT_FDCWD, "file", wrong_read, 0));
    CALL(utimensat(AT_FDCWD, "none", both, 0));
    CALL(utimensat(AT_FDCWD, "", both, 0));
    CALL(utimensat(AT_FDCWD, "file/", both, 0));
    CALL(utimensat(AT_FDCWD, "file", both, 0x10000));
    CALL(utimensat(700, "file", both, 0));
    CALL(utimensat(file, "file", both, 0));
    SAY_TEXT(date_of("file"));

    CALL(futimens(file, other));
    SAY_TEXT(date_of("file"));
    CALL(futimens(file, NULL));
    SAY("%d", is_now("file"));
    CALL(futimens(file, wrong));
    CALL(futimens(700, both));
    CALL(futimens(folder, both));
    SAY_TEXT(date_of("."));
    MUST(pipe(ends) == 0 && (device = open("/dev/null", O_RDWR)) >= 0);
    CALL(futimens(ends[0], both));
    CALL(futimens(ends[1], wrong));
    /* A stream has none, so nothing is refused. In Linux /dev/null isn't ours. */
    CALL_OURS("0", futimens(device, both));
    CALL_OURS("0", utimensat(AT_FDCWD, "/dev/null", both, 0));
    MUST(close(ends[0]) == 0 && close(ends[1]) == 0 && close(device) == 0);

    /* The mark doesn't keep its owner from it, and stays. */
    CALL(chmod("file", 0444));
    CALL(utimensat(AT_FDCWD, "file", both, 0));
    SAY_TEXT(date_of("file"));
    SAY_TEXT(stat_at(AT_FDCWD, "file", 0));
    CALL(chmod("file", 0644));

    CALL(utimes("file", old_form));
    SAY_TEXT(date_of("file"));
    CALL(utimes("file", old_wrong));
    CALL(utimes("file", NULL));
    SAY("%d", is_now("file"));
    CALL(futimes(file, old_form));
    SAY_TEXT(date_of("file"));
    CALL(lutimes("link", old_form));
    SAY_TEXT(date_of("link"));
    CALL(utime("file", &oldest));
    SAY_TEXT(date_of("file"));
    CALL(futimesat(folder, "file", old_form));
    SAY_TEXT(date_of("file"));
    CALL(utime("none", &oldest));
    CALL(utime("file", NULL));
    SAY("%d", is_now("file"));

    MUST(close(file) == 0 && close(folder) == 0);
    MUST(unlink("link") == 0 && unlink("file") == 0 && rmdir("folder") == 0);
}

/* ---- Owners ---- */

static void owners(void)
{
    int file, folder;

    make_file("file", "");
    MUST(symlink("nothing", "link") == 0);
    CALL(file = open("file", O_RDONLY));
    CALL(folder = open(".", O_RDONLY));
    CALL(chown("file", ME, MY_GROUP));
    CALL(chown("file", -1, -1));
    CALL(chown("file", ME, -1));
    CALL(chown("file", -1, MY_GROUP));
    CALL(chown("file", 0, -1));
    CALL(chown("file", -1, 0));
    CALL(chown("file", 12345, MY_GROUP));
    CALL(chown("none", ME, MY_GROUP));
    CALL(chown("none", 0, 0));
    CALL(chown("", ME, MY_GROUP));
    CALL(chown("file/", ME, MY_GROUP));
    CALL(chown("link", ME, MY_GROUP));
    CALL(lchown("link", ME, MY_GROUP));
    CALL(lchown("link", 0, -1));
    CALL(fchown(file, ME, MY_GROUP));
    CALL(fchown(file, 0, MY_GROUP));
    CALL(fchown(700, ME, MY_GROUP));
    CALL(fchownat(folder, "file", ME, -1, 0));
    CALL(fchownat(folder, "link", ME, -1, 0));
    CALL(fchownat(folder, "link", ME, -1, AT_SYMLINK_NOFOLLOW));
    CALL(fchownat(folder, "file", 0, 0, 0));
    CALL(fchownat(folder, "file", ME, -1, 0x10000));
    CALL(fchownat(700, "file", ME, -1, 0));
    CALL(fchownat(file, "file", ME, -1, 0));
    MUST(close(file) == 0 && close(folder) == 0 && unlink("file") == 0 && unlink("link") == 0);
}

/* ---- Reading and writing at a place ---- */

static void places(void)
{
    char text[20] = "";
    int file, folder, only, ends[2];
    struct stat is;

    make_file("file", "abcdefghij");
    CALL(file = open("file", O_RDWR));
    CALL(read(file, text, 2));
    SAY("%.2s", text);
    CALL(pread(file, text, 3, 6));
    SAY("%.3s", text);
    CALL(read(file, text, 2));
    SAY("%.2s", text);
    CALL(pread(file, text, 10, 8));
    CALL(pread(file, text, 10, 10));
    CALL(pread(file, text, 10, 1000));
    CALL(pread(file, text, 0, 2));
    CALL(pread(file, text, 1, -1));
    CALL(pwrite(file, "XY", 2, 1));
    CALL(pwrite(file, "end", 3, 12)); /* leaves a hole */
    CALL(pwrite(file, "", 0, 50));
    CALL(pwrite(file, "x", 1, -1));
    CALL(lseek(file, 0, SEEK_CUR));
    CALL(pread(file, text, 20, 0));
    SAY("%.10s %d %d %.3s", text, text[10], text[11], text + 12);
    CALL(close(file));
    CALL(pread(file, text, 1, 0));
    CALL(pwrite(file, text, 1, 0));

    CALL(file = open("file", O_RDWR | O_APPEND));
    CALL(pwrite(file, "last", 4, 0));
    CALL(pread(file, text, 20, 12));
    SAY("%.7s", text);
    CALL(lseek(file, 0, SEEK_CUR));
    CALL(close(file));

    CALL(only = open("file", O_RDONLY));
    CALL(pwrite(only, "x", 1, 0));
    CALL(posix_fallocate(only, 0, 5));
    CALL(close(only));
    CALL(only = open("file", O_WRONLY));
    CALL(pread(only, text, 1, 0));
    CALL(close(only));
    CALL(folder = open(".", O_RDONLY));
    CALL(pread(folder, text, 1, 0));
    CALL(pwrite(folder, text, 1, 0));
    CALL(close(folder));
    MUST(pipe(ends) == 0);
    CALL(pread(ends[0], text, 1, 0));
    CALL(pwrite(ends[1], text, 1, 0));
    CALL(pwrite(ends[0], text, 1, 0));

    CALL(file = open("file", O_RDWR));
    CALL(posix_fallocate(file, 0, 5));
    CALL(fstat(file, &is));
    SAY("%d", (int)is.st_size);
    CALL(posix_fallocate(file, 90, 10));
    CALL(fstat(file, &is));
    SAY("%d", (int)is.st_size);
    CALL(pread(file, text, 1, 99));
    SAY("%d", text[0]);
    CALL(posix_fallocate(file, 0, 0));
    CALL(posix_fallocate(file, -1, 10));
    CALL(posix_fallocate(700, 0, 10));
    CALL(posix_fallocate(ends[1], 0, 10));
    CALL(posix_fadvise(file, 0, 0, POSIX_FADV_SEQUENTIAL));
    CALL(posix_fadvise(700, 0, 0, POSIX_FADV_SEQUENTIAL));

    /* They save all that is open, also what a new program doesn't get. */
    CALL(only = open("file", O_WRONLY | O_CLOEXEC));
    CALL(write(only, "saved", 5));
    sync();
    CALL(syncfs(file));
    CALL(syncfs(ends[0]));
    CALL(syncfs(700));
    MUST(close(only) == 0 && close(ends[0]) == 0 && close(ends[1]) == 0 && close(file) == 0 && unlink("file") == 0);
}

/* ---- What may be there, and the room ---- */

static void limits(void)
{
    int file;
    struct statvfs space;
    struct statfs other;

    make_file("file", "");
    CALL(file = open("file", O_RDONLY));
    CALL(pathconf("file", _PC_NAME_MAX));
    CALL(pathconf(".", _PC_PIPE_BUF));
    CALL(pathconf(".", _PC_NO_TRUNC));
    CALL(pathconf(".", _PC_CHOWN_RESTRICTED));
    CALL(pathconf(".", 1000));
    CALL(pathconf(".", -1));
    CALL(pathconf("none", _PC_NAME_MAX));
    CALL(pathconf("", _PC_NAME_MAX));
    CALL(fpathconf(file, _PC_NAME_MAX));
    CALL(fpathconf(file, 1000));
    CALL(fpathconf(700, _PC_NAME_MAX));
    /* Those of the kernel: a file has one name, and a path 1,023 characters. */
    CALL_OURS("1", pathconf("file", _PC_LINK_MAX));
    CALL_OURS("1024", pathconf("file", _PC_PATH_MAX));
    CALL_OURS("-1", pathconf("file", _PC_FILESIZEBITS)); /* not known, and no error */

    CALL(statvfs("file", &space));
    SAY("%d %d", (int)(space.f_flag & ST_RDONLY), (int)space.f_namemax);
    CALL(statvfs("none", &space));
    CALL(statvfs("", &space));
    CALL(statvfs("file/x", &space));
    CALL(fstatvfs(file, &space));
    CALL(fstatvfs(700, &space));
    CALL(statfs(".", &other));
    CALL(statfs("none", &other));
    CALL(fstatfs(file, &other));
    CALL(fstatfs(700, &other));
    MUST(other.f_bsize > 0 && space.f_bsize > 0 && close(file) == 0 && unlink("file") == 0);
}

/* ---- A name that is only the library's ---- */

static void terminal_name(void)
{
    SAY_TEXT(stat_at(AT_FDCWD, "/dev/tty", 0));
    SAY_TEXT(stat_at(AT_FDCWD, "/dev/tty", AT_SYMLINK_NOFOLLOW));
    SAY_TEXT(stat_at(AT_FDCWD, "/dev/tty/", 0));
    say(__LINE__, "ENOENT", "%s", stat_at(AT_FDCWD, "/dev/tty/x", 0)); /* ENOTDIR in Linux */
    CALL(access("/dev/tty", F_OK));
    CALL(access("/dev/tty", R_OK | W_OK));
    CALL(access("/dev/tty", X_OK));
    MUST(symlink("/dev/tty", "link") == 0);
    SAY_TEXT(stat_at(AT_FDCWD, "link", 0));
    MUST(unlink("link") == 0);
}

/* ---- Starting what is open ---- */

static const char *started(int number, char *const args[])
{
    const pid_t child = vfork();

    if (child == 0) {
        fexecve(number, args, environ);
        _exit(100 + (errno == EACCES ? 1 : errno == EBADF ? 2 : errno == ENOENT ? 3 : 0));
    }
    return end_of(child);
}

static void start_open(void)
{
    char *const args[] = { "again", "exit", "7", NULL };
    int file, folder, text, ends[2];

    MUST(pipe(ends) == 0);
    CALL(file = open(CHILD, O_RDONLY | O_CLOEXEC));
    SAY_TEXT(started(file, args));
    CALL(folder = open(".", O_RDONLY | O_CLOEXEC));
    SAY_TEXT(started(folder, args));
    SAY_TEXT(started(700, args));
    SAY_TEXT(started(ends[0], args));
    make_file("text", "abc");
    CALL(text = open("text", O_RDONLY | O_CLOEXEC));
    SAY_TEXT(started(text, args)); /* it hasn't the mark */
    MUST(close(file) == 0 && close(folder) == 0 && close(text) == 0 && close(ends[0]) == 0 && close(ends[1]) == 0);
    MUST(unlink("text") == 0);
}

static int compare(void)
{
    umask(022);
    compare_begin();
    children_begin();
    from_folders();
    dates();
    owners();
    places();
    limits();
    terminal_name();
    start_open();
    children_end();
    return compare_end();
}

/* ---- Only for us ---- */

#ifndef ON_LINUX

static long long second_of(const char *path)
{
    struct stat is;

    MUST(stat(path, &is) == 0);
    return is.st_mtime;
}

/* A card keeps dates from 1980, in steps of 2 seconds, and says how much room it has. */
static int card(void)
{
    const struct timespec early[2] = { AT(0, 0), AT(0, 0) }, odd[2] = { AT(0, 0), AT(1000000001, 0) };
    struct statvfs space, less;
    struct statfs other;
    struct stat is;
    int file;

    make_file("/sd/file", "hello");
    MUST(utimensat(AT_FDCWD, "/sd/file", early, 0) == 0 && second_of("/sd/file") / 86400 == 3652);
    MUST(utimensat(AT_FDCWD, "/sd/file", odd, 0) == 0 && llabs(second_of("/sd/file") - 1000000001) <= 1);
    MUST(chmod("/sd/file", 0444) == 0 && utimensat(AT_FDCWD, "/sd/file", early, 0) == 0);
    MUST(second_of("/sd/file") / 86400 == 3652 && access("/sd/file", W_OK) == -1 && chmod("/sd/file", 0644) == 0);

    MUST(statvfs("/sd", &space) == 0 && space.f_blocks > 400 && statvfs("/sd/file", &space) == 0 && stat("/sd/file", &is) == 0);
    MUST(space.f_frsize == 4096 && space.f_blocks > 400 && space.f_blocks <= 500 && space.f_flag == 0);
    MUST(space.f_bfree > 0 && space.f_bfree <= space.f_blocks && space.f_bavail == space.f_bfree);
    MUST(space.f_fsid == (unsigned long)is.st_dev && is.st_dev != 0);
    MUST((file = open("/sd/file", O_RDWR)) >= 0 && posix_fallocate(file, 0, 100 * 4096) == 0 && fsync(file) == 0);
    MUST(fstatvfs(file, &less) == 0 && space.f_bfree - less.f_bfree >= 99 && space.f_bfree - less.f_bfree <= 101);
    MUST(pwrite(file, "x", 1, 409599) == 1 && pread(file, &(char[1]){ 0 }, 1, 409599) == 1);

    /* Also by a link, and of what was removed while it is open. */
    MUST(symlink("/sd/file", "/tmp/to-card") == 0 && statfs("/tmp/to-card", &other) == 0);
    MUST(other.f_blocks == space.f_blocks && other.f_bfree == less.f_bfree && other.f_namelen == 255);
    MUST(unlink("/tmp/to-card") == 0 && unlink("/sd/file") == 0);
    MUST(fstatfs(file, &other) == 0 && other.f_blocks == space.f_blocks && close(file) == 0);
    return 0;
}

/* What differs on purpose, and the folders that Linux doesn't have. */
static int only_ours(void)
{
    char *const args[] = { "again", "exit", "7", NULL };
    const struct timespec both[2] = { AT(0, 0), AT(1000, 0) };
    const struct timespec first[2] = { AT(0, 0), AT(INT64_MIN, 0) }, last[2] = { AT(0, 0), AT(INT64_MAX, 999999999) };
    struct statvfs space;
    int file, folder;

    MUST(statvfs("/rom/lib/posix.1", &space) == 0 && space.f_flag == ST_RDONLY && space.f_bfree == 0);
    MUST(statvfs("/lib", &space) == 0 && space.f_flag == ST_RDONLY);
    for (const char *path = "/\0/tmp\0/dev\0/dev/null\0/proc\0"; *path; path += strlen(path) + 1)
        MUST(statvfs(path, &space) == 0 && space.f_flag == 0 && space.f_blocks == 0 && space.f_bfree == 0);
    MUST(utimensat(AT_FDCWD, "/rom/lib/posix.1", both, 0) == -1 && errno == EACCES);
    MUST((folder = open("/rom", O_RDONLY)) >= 0 && faccessat(folder, "lib/posix.1", R_OK, 0) == 0);
    MUST(faccessat(folder, "lib/posix.1", W_OK, 0) == -1 && errno == EROFS && close(folder) == 0);
    MUST((folder = open("/", O_RDONLY)) >= 0 && faccessat(folder, "rom/lib", X_OK, 0) == 0 && close(folder) == 0);

    /* What is open is found by its path. */
    make_file("/tmp/one", "");
    MUST((file = open("/tmp/one", O_RDWR)) >= 0 && rename("/tmp/one", "/tmp/two") == 0);
    MUST(futimens(file, both) == -1 && errno == ENOENT && fexecve(file, args, environ) == -1 && errno == ENOENT);
    make_file("/tmp/one", "");
    MUST(futimens(file, both) == -1 && errno == ENOENT && second_of("/tmp/one") != 1000);
    MUST(pwrite(file, "abc", 3, 0) == 3 && fchown(file, 1000, 1000) == 0 && posix_close(file, 0) == 0);
    MUST(posix_close(file, 0) == -1 && errno == EBADF);
    MUST(text_of("/tmp/two")[0] == 'a' && unlink("/tmp/two") == 0);

    /* The kernel keeps the years from 1 until 9999. */
    MUST(utimensat(AT_FDCWD, "/tmp/one", first, 0) == 0 && second_of("/tmp/one") == -62135596800);
    MUST(utimensat(AT_FDCWD, "/tmp/one", last, 0) == 0 && second_of("/tmp/one") == 253402300799);
    MUST(unlink("/tmp/one") == 0);
    return 0;
}

#endif

int main(int count, char **args)
{
    const int result = count > 2 ? child_acts(count, args) : -1;

    if (result >= 0)
        return result;
    if (count < 2)
        return compare();
#ifndef ON_LINUX
    switch (*args[1]) {
    case 'c': return card();
    case 'o': return only_ours();
    }
#endif
    return 1;
}
