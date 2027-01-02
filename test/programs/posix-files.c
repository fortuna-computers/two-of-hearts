/* The files and folders of posix.1, compared with Linux (posix-compare.h). Without arguments: all that is compared.
 * With a letter: what only we have, and what is measured. test/kernel/posix.c starts it. */
#ifndef ON_LINUX
#include "posix-files-linux.h"
#define ITSELF "" /* it starts no other */
#endif
#include "posix-compare.h"

#include <dirent.h>
#include <limits.h>
#include <time.h>

/* NULL as text, and the errno. */
#define CALL_TEXT(call) say(__LINE__, NULL, "%s: %s", #call, text_or_error((errno = 0, call)))

static const char *text_or_error(const char *text)
{
    return text ? text : error_name();
}

/* The two that are never the same: in a line they are this. */
static const char *without_folder(const char *path)
{
    const size_t length = strlen(compare_folder);

    return path && strncmp(path, compare_folder, length) == 0 ? path + length : path;
}

static void make_file(const char *path, const char *text)
{
    int file = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);

    MUST(file >= 0 && write(file, text, strlen(text)) == (ssize_t)strlen(text) && close(file) == 0);
}

static const char *type_name(mode_t mode)
{
    return S_ISREG(mode) ? "file" : S_ISDIR(mode) ? "folder" : S_ISLNK(mode) ? "link" : S_ISCHR(mode) ? "device"
           : S_ISFIFO(mode) ? "pipe" : "something else";
}

/* What two systems can agree on: not the size of a folder, and its links. */
static const char *described(int result, const struct stat *is)
{
    static char text[100];

    if (result < 0)
        return error_name();
    if (S_ISDIR(is->st_mode))
        snprintf(text, sizeof text, "folder %o", is->st_mode & 07777);
    else
        snprintf(text, sizeof text, "%s %o, %lld bytes, %d name", type_name(is->st_mode), is->st_mode & 07777,
                 (long long)is->st_size, (int)is->st_nlink);
    return text;
}

static const char *stat_text(const char *path)
{
    struct stat is;

    return described(stat(path, &is), &is);
}

static const char *lstat_text(const char *path)
{
    struct stat is;

    return described(lstat(path, &is), &is);
}

static const char *fstat_text(int number)
{
    struct stat is;

    return described(fstat(number, &is), &is);
}

static bool is_same(const char *a, const char *b)
{
    struct stat one, other;

    MUST(stat(a, &one) == 0 && stat(b, &other) == 0);
    return one.st_ino == other.st_ino && one.st_dev == other.st_dev;
}

static bool is_same_open(int number, const char *path)
{
    struct stat one, other;

    MUST(fstat(number, &one) == 0 && stat(path, &other) == 0);
    return one.st_ino == other.st_ino && one.st_dev == other.st_dev;
}

/* ---- What a thing is ---- */

static void looking(void)
{
    char long_name[300];
    struct stat is;
    int file, ends[2];
    time_t now;

    memset(long_name, 'a', sizeof long_name);
    long_name[sizeof long_name - 1] = '\0';
    make_file("file", "hello");
    MUST(mkdir("folder", 0755) == 0);
    make_file("folder/inside", "");

    CALL_TEXT(stat_text("file"));
    CALL_TEXT(stat_text("folder"));
    CALL_TEXT(stat_text("folder/"));
    CALL_TEXT(stat_text("folder/."));
    CALL_TEXT(stat_text("folder/.."));
    CALL_TEXT(stat_text("."));
    CALL_TEXT(stat_text("./folder//inside"));
    CALL_TEXT(stat_text("none"));
    CALL_TEXT(stat_text(""));
    CALL_TEXT(stat_text("none/file"));
    CALL_TEXT(stat_text("file/x"));
    CALL_TEXT(stat_text("file/"));
    CALL_TEXT(stat_text("file/."));
    CALL_TEXT(stat_text(long_name));
    CALL_TEXT(lstat_text("file"));
    CALL_TEXT(lstat_text("folder"));
    CALL_TEXT(lstat_text("none"));
    CALL_TEXT(lstat_text("file/"));
    CALL_TEXT(stat_text("/dev/null"));
    CALL_TEXT(lstat_text("/dev/null"));

    SAY("%d %d %d", is_same("file", "./file"), is_same("file", "folder/inside"), is_same("folder", "folder/."));
    SAY("%d %d", is_same("/", "/."), is_same("/", "/tmp"));
    SAY("%d", is_same("/dev/null", "/dev/../dev/null"));

    CALL(file = open("file", O_RDWR));
    CALL_TEXT(fstat_text(file));
    SAY("%d %d", is_same_open(file, "file"), is_same_open(file, "folder/inside"));
    CALL(write(file, "longer than it was", 18));
    CALL_TEXT(fstat_text(file));
    CALL_TEXT(stat_text("file"));
    CALL(rename("file", "other"));
    CALL_TEXT(fstat_text(file));
    SAY("%d", is_same_open(file, "other"));
    CALL(rename("other", "file"));
    CALL(close(file));
    CALL_TEXT(fstat_text(file));
    CALL_TEXT(fstat_text(-1));
    CALL(file = open("folder", O_RDONLY));
    CALL_TEXT(fstat_text(file));
    SAY("%d", is_same_open(file, "folder"));
    CALL(close(file));
    CALL(file = open("/dev/null", O_RDWR));
    CALL_TEXT(fstat_text(file));
    SAY("%d", is_same_open(file, "/dev/null"));
    CALL(close(file));
    MUST(pipe(ends) == 0);
    /* A pipe has the permissions of any other stream. */
    for (int i = 0; i < 2; i++)
        say(__LINE__, "pipe 666, 0 bytes, 1 name", "%s", fstat_text(ends[i]));
    MUST(close(ends[0]) == 0 && close(ends[1]) == 0);

    /* It was written just now. Linux takes the time of the last tick of its clock. */
    MUST(stat("/", &is) == 0 && S_ISDIR(is.st_mode));
    MUST(stat("file", &is) == 0 && time(&now) != -1);
    SAY("%d %d", is.st_mtime >= now - 10 && is.st_mtime <= now + 1, is.st_mtim.tv_nsec < 1000000000);
    SAY("%d %d", (int)is.st_blksize, is.st_blocks * 512 >= is.st_size);

    MUST(unlink("folder/inside") == 0 && rmdir("folder") == 0 && unlink("file") == 0);
}

/* ---- Permissions ---- */

static void may_i(void)
{
    make_file("file", "");
    MUST(mkdir("folder", 0755) == 0);
    CALL(access("file", F_OK));
    CALL(access("file", R_OK));
    CALL(access("file", W_OK));
    CALL(access("file", R_OK | W_OK));
    CALL(access("file", X_OK));
    CALL(access("file", 8));
    CALL(access("folder", R_OK | W_OK | X_OK));
    CALL(access("none", F_OK));
    CALL(access("", F_OK));
    CALL(access("file/", F_OK));
    CALL(access("file/x", F_OK));
    CALL(access("/dev/null", R_OK | W_OK));
    CALL(access("/dev/null", X_OK));
    CALL(access("/", X_OK));

    CALL(chmod("file", 0755));
    CALL_TEXT(stat_text("file"));
    CALL(access("file", X_OK));
    CALL(chmod("file", 0444));
    CALL_TEXT(stat_text("file"));
    CALL(access("file", W_OK));
    CALL(access("file", R_OK));
    CALL(access("file", X_OK));
    CALL(open("file", O_WRONLY));
    CALL(open("file", O_RDONLY | O_TRUNC));
    CALL(truncate("file", 3));
    CALL(chmod("file", 0555));
    CALL_TEXT(stat_text("file"));
    CALL(chmod("file", 0644));
    CALL_TEXT(stat_text("file"));
    CALL(access("file", R_OK | W_OK));
    CALL(chmod("file", 0600));
    /* Only whether the owner may write and run it is kept. */
    say(__LINE__, "0600: file 644, 0 bytes, 1 name", "0600: %s", stat_text("file"));
    CALL(chmod("file", 04711));
    say(__LINE__, "04711: file 755, 0 bytes, 1 name", "04711: %s", stat_text("file"));
    CALL(chmod("folder", 0555));
    CALL_TEXT(stat_text("folder"));
    CALL(access("folder", W_OK));
    CALL(chmod("folder", 0755));
    CALL_TEXT(stat_text("folder"));
    CALL(chmod("none", 0644));
    CALL(chmod("file/", 0644));

    int file, ends[2];

    CALL(file = open("file", O_RDWR));
    CALL(fchmod(file, 0444));
    CALL_TEXT(stat_text("file"));
    CALL_TEXT(fstat_text(file));
    CALL(write(file, "abc", 3)); /* who has it open goes on */
    CALL(close(file));
    CALL(fchmod(file, 0644));
    CALL(file = open("folder", O_RDONLY));
    CALL(fchmod(file, 0555));
    CALL_TEXT(stat_text("folder"));
    CALL(fchmod(file, 0755));
    CALL(close(file));
    MUST(pipe(ends) == 0);
    CALL(fchmod(ends[0], 0600));
    MUST(close(ends[0]) == 0 && close(ends[1]) == 0);
    CALL(unlink("file")); /* read-only */
    MUST(chmod("folder", 0555) == 0);
    CALL(rmdir("folder"));
}

/* What is new has the two marks too, less those of umask. */
static void new_ones(void)
{
    int file;

    CALL(umask(0027));
    CALL(umask(022));
    CALL(file = open("a", O_WRONLY | O_CREAT, 0755));
    CALL(close(file));
    CALL_TEXT(stat_text("a"));
    CALL(file = open("b", O_WRONLY | O_CREAT | O_EXCL, 0444));
    CALL(write(file, "abc", 3));
    CALL(close(file));
    CALL_TEXT(stat_text("b"));
    CALL(file = open("b", O_RDONLY | O_CREAT, 0755)); /* it is there already */
    CALL(close(file));
    CALL_TEXT(stat_text("b"));
    CALL(file = creat("c", 0555));
    CALL(close(file));
    CALL_TEXT(stat_text("c"));
    CALL(file = open("d", O_WRONLY | O_CREAT, 0666));
    CALL(close(file));
    CALL_TEXT(stat_text("d"));
    CALL(mkdir("e", 0777));
    CALL_TEXT(stat_text("e"));
    CALL(mkdir("f", 0555));
    CALL_TEXT(stat_text("f"));
    CALL(umask(0333));
    CALL(file = open("g", O_WRONLY | O_CREAT, 0777));
    CALL(close(file));
    CALL_TEXT(stat_text("g"));
    CALL(mkdir("h", 0777));
    CALL(umask(022));
    CALL(access("h", W_OK));
    for (char name[] = "a"; *name <= 'h'; ++*name)
        MUST(remove(name) == 0);
}

/* ---- Creating and removing ---- */

static void creating(void)
{
    char text[20];
    int file;

    make_file("file", "hello");
    CALL(mkdir("a", 0755));
    CALL(mkdir("a", 0755));
    CALL(mkdir("a/", 0755));
    CALL(mkdir("file", 0755));
    CALL(mkdir("file/b", 0755));
    CALL(mkdir("none/b", 0755));
    CALL(mkdir("", 0755));
    CALL(mkdir(".", 0755));
    CALL(mkdir("/", 0755));
    CALL(mkdir("/tmp", 0755));
    CALL(mkdir("a/b/", 0755));
    CALL_TEXT(stat_text("a/b"));

    CALL(rmdir("a"));
    CALL(rmdir("none"));
    CALL(rmdir(""));
    CALL(rmdir("file"));
    CALL(rmdir("file/"));
    CALL(rmdir("file/x"));
    CALL(rmdir("a/b/."));
    CALL(rmdir("a/b/.."));
    CALL(rmdir("."));
    CALL(rmdir("/"));
    CALL(rmdir("a/b/"));
    CALL_TEXT(stat_text("a/b"));

    CALL(unlink("a"));
    CALL(unlink("a/"));
    CALL(unlink("."));
    CALL(unlink("none"));
    CALL(unlink(""));
    CALL(unlink("file/"));
    CALL(unlink("file/x"));
    CALL(rmdir("a"));

    /* Removed while it is open. */
    CALL(file = open("file", O_RDWR));
    CALL(unlink("file"));
    CALL_TEXT(stat_text("file"));
    CALL(read(file, text, 3));
    SAY("%.3s", text);
    CALL(write(file, "LO!", 3));
    CALL(lseek(file, 0, SEEK_SET));
    CALL(read(file, text, sizeof text));
    SAY("%.6s", text);
    /* The number of names stays 1. */
    say(__LINE__, "removed: file 644, 6 bytes, 1 name", "removed: %s", fstat_text(file));

    /* Another takes the name of one that is open. */
    make_file("new", "new");
    make_file("old", "old");
    CALL(close(file));
    CALL(file = open("old", O_RDONLY));
    CALL(rename("new", "old"));
    CALL(read(file, text, sizeof text));
    SAY("%.3s", text);
    SAY("%d", is_same_open(file, "old"));
    CALL(close(file));
    CALL(file = open("old", O_RDONLY));
    CALL(read(file, text, sizeof text));
    SAY("%.3s", text);
    CALL(close(file));

    CALL(truncate("old", 1));
    CALL_TEXT(stat_text("old"));
    CALL(truncate("old", 1000));
    CALL_TEXT(stat_text("old"));
    CALL(truncate("old", -1));
    CALL(truncate("none", 1));
    CALL(truncate(".", 1));
    CALL(truncate("/dev/null", 1));
    CALL(truncate("old/", 1));
    /* A file has one name here. */
    CALL_OURS("-1 EPERM", link("old", "second"));
    unlink("second");
    MUST(unlink("old") == 0);
}

/* ---- The current folder ---- */

static void current(void)
{
    char text[PATH_MAX], *memory;
    int folder;

    MUST(mkdir("a", 0755) == 0 && mkdir("a/b", 0755) == 0);
    make_file("file", "");
    CALL_TEXT(without_folder(getcwd(text, sizeof text)));
    CALL(chdir("a"));
    CALL_TEXT(without_folder(getcwd(text, sizeof text)));
    CALL(chdir("./b/"));
    CALL_TEXT(without_folder(getcwd(text, sizeof text)));
    CALL(chdir("../.."));
    CALL_TEXT(without_folder(getcwd(text, sizeof text)));
    CALL(chdir("none"));
    CALL(chdir("file"));
    CALL(chdir("file/x"));
    CALL(chdir("/dev/null"));
    CALL(chdir(""));
    CALL_TEXT(without_folder(getcwd(text, sizeof text)));

    CALL(folder = open("a", O_RDONLY));
    CALL(fchdir(folder));
    CALL_TEXT(without_folder(getcwd(text, sizeof text)));
    CALL(close(folder));
    CALL(fchdir(folder));
    CALL(folder = open("../file", O_RDONLY));
    CALL(fchdir(folder));
    CALL(close(folder));

    CALL_TEXT(getcwd(text, 2));
    CALL_TEXT(getcwd(text, 0));
    CALL_TEXT(getcwd(text, strlen(compare_folder) + 2));
    CALL_TEXT(without_folder(getcwd(text, strlen(compare_folder) + 3)));
    CALL_TEXT(getcwd(NULL, 2));
    memory = getcwd(NULL, 0);
    SAY("%s", without_folder(memory));
    free(memory);
    memory = getcwd(NULL, 500);
    SAY("%s", without_folder(memory));
    free(memory);
    CALL(chdir("/"));
    CALL_TEXT(getcwd(text, 2));
    CALL(chdir(compare_folder));

    /* $PWD, if it is right. */
    MUST(setenv("PWD", "/tmp/../tmp", 1) == 0);
    memory = get_current_dir_name();
    SAY("%s", without_folder(memory));
    free(memory);
    snprintf(text, sizeof text, "%s/./", compare_folder);
    MUST(setenv("PWD", text, 1) == 0);
    memory = get_current_dir_name();
    SAY("%s", without_folder(memory));
    free(memory);
    MUST(unsetenv("PWD") == 0);

    /* Without the folder in which we are. */
    CALL(chdir("a/b"));
    CALL(rmdir("../b"));
    CALL_TEXT(getcwd(text, sizeof text));
    CALL(open("x", O_WRONLY | O_CREAT, 0644));
    CALL_TEXT(stat_text("x"));
    MUST(chdir(compare_folder) == 0 && rmdir("a") == 0 && unlink("file") == 0);
}

/* ---- Links ---- */

static const char *link_text(const char *path)
{
    static char text[1100];
    ssize_t size = readlink(path, text, sizeof text - 1);

    if (size < 0)
        return error_name();
    text[size] = '\0';
    return text;
}

static const char *real_text(const char *path)
{
    static char text[PATH_MAX];

    return without_folder(realpath(path, text));
}

static void links(void)
{
    char text[20] = "---------", *memory;

    MUST(mkdir("folder", 0755) == 0 && mkdir("folder/deep", 0755) == 0);
    make_file("folder/file", "hello");
    make_file("file", "abc");
    CALL(symlink("file", "to-file"));
    CALL(symlink("folder", "to-folder"));
    CALL(symlink("nothing", "to-nothing"));
    CALL(symlink("itself", "itself"));
    CALL(symlink("../file", "folder/up"));
    CALL(symlink("folder/deep", "to-deep"));
    CALL(symlink("../file", "folder/deep/up"));
    CALL(symlink("to-file", "to-link"));
    CALL(symlink("x", "file"));
    CALL(symlink("x", "to-nothing"));
    CALL(symlink("x", "none/x"));
    CALL(symlink("x", "file/x"));
    CALL(symlink("", "new"));
    CALL(symlink("x", ""));
    CALL(symlink("x", "new/"));
    CALL(symlink("x", "folder/"));
    CALL(symlink("x", "/"));

    CALL_TEXT(link_text("to-file"));
    CALL_TEXT(link_text("folder/up"));
    CALL_TEXT(link_text("to-folder/up"));
    CALL_TEXT(link_text("itself"));
    CALL_TEXT(link_text("file"));
    CALL_TEXT(link_text("folder"));
    CALL_TEXT(link_text("to-folder/"));
    CALL_TEXT(link_text("none"));
    CALL_TEXT(link_text(""));
    CALL_TEXT(link_text("/"));
    CALL_TEXT(link_text("file/x"));
    CALL(readlink("to-file", text, 2)); /* it cuts */
    SAY("%s", text);
    CALL(readlink("to-file", text, 4));
    SAY("%s", text);
    CALL(readlink("to-file", text, 0));

    CALL_TEXT(stat_text("to-file"));
    CALL_TEXT(lstat_text("to-file"));
    CALL_TEXT(stat_text("to-link"));
    CALL_TEXT(lstat_text("to-link"));
    CALL_TEXT(stat_text("to-folder"));
    CALL_TEXT(lstat_text("to-folder"));
    CALL_TEXT(lstat_text("to-folder/"));
    CALL_TEXT(lstat_text("to-file/"));
    CALL_TEXT(stat_text("to-folder/file"));
    CALL_TEXT(stat_text("to-nothing"));
    CALL_TEXT(lstat_text("to-nothing"));
    CALL_TEXT(stat_text("itself"));
    CALL_TEXT(lstat_text("itself"));
    CALL_TEXT(stat_text("itself/x"));
    CALL_TEXT(stat_text("folder/up"));
    CALL_TEXT(stat_text("to-folder/up"));
    /* `..` in a link is of where the folder really is. */
    CALL_TEXT(stat_text("to-deep/up"));
    SAY("%d %d", is_same("to-deep/up", "folder/file"), is_same("to-link", "file"));
    CALL(access("to-nothing", F_OK));
    CALL(access("to-file", R_OK));

    CALL(chmod("to-file", 0444));
    CALL_TEXT(stat_text("file"));
    CALL(chmod("to-file", 0644));
    CALL(truncate("to-file", 1));
    CALL_TEXT(stat_text("file"));
    CALL(mkdir("to-nothing", 0755));
    CALL(rmdir("to-folder"));
    CALL(rmdir("to-folder/"));
    CALL(unlink("to-folder/"));

    CALL_TEXT(real_text("."));
    CALL_TEXT(real_text("file"));
    CALL_TEXT(real_text("./folder/../file"));
    CALL_TEXT(real_text("to-link"));
    CALL_TEXT(real_text("to-folder/file"));
    CALL_TEXT(real_text("to-deep/up"));
    CALL_TEXT(real_text("to-deep/"));
    CALL_TEXT(real_text("file/"));
    CALL_TEXT(real_text("to-file/x"));
    CALL_TEXT(real_text("to-nothing"));
    CALL_TEXT(real_text("itself"));
    CALL_TEXT(real_text("none"));
    CALL_TEXT(real_text(""));
    CALL_TEXT(real_text("/"));
    CALL_TEXT(real_text("//tmp/."));
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wnonnull"
    CALL_TEXT(real_text(NULL));
#pragma GCC diagnostic pop
    memory = realpath("to-file", NULL);
    SAY("%s", without_folder(memory));
    free(memory);

    /* Here `..` takes the name of a link away. Elsewhere it goes up from where the link leads. */
    say(__LINE__, "1", "%d", is_same("to-deep/..", "."));
    CALL(chdir("to-deep"));
    say(__LINE__, "/to-deep", "%s", without_folder(getcwd(NULL, 0)));
    CALL(chdir(compare_folder));

    CALL(unlink("to-folder"));
    CALL(unlink("itself"));
    CALL_TEXT(stat_text("folder"));
    MUST(unlink("to-file") == 0 && unlink("to-nothing") == 0 && unlink("to-link") == 0 && unlink("to-deep") == 0);
    MUST(unlink("folder/up") == 0 && unlink("folder/deep/up") == 0 && unlink("folder/file") == 0);
    MUST(unlink("file") == 0 && rmdir("folder/deep") == 0 && rmdir("folder") == 0);
}

/* ---- Listing ---- */

static int dots_too(const struct dirent *entry)
{
    (void)entry;
    return 1;
}

static int without_dots(const struct dirent *entry)
{
    return entry->d_name[0] != '.';
}

static void say_all(int source_line, const char *path, int (*wanted)(const struct dirent *))
{
    struct dirent **names;
    int count = scandir(path, &names, wanted, alphasort);

    say(source_line, NULL, "%d names", count);
    for (int i = 0; i < count; i++) {
        say(source_line, NULL, "%s: %d", names[i]->d_name, names[i]->d_type);
        free(names[i]);
    }
    if (count >= 0)
        free(names);
}

static int count_names(DIR *folder)
{
    int count = 0;

    errno = 0;
    while (readdir(folder))
        count++;
    MUST(errno == 0);
    return count;
}

static void listing(void)
{
    struct dirent *entry, **names;
    DIR *folder;
    int number, seen = 0;
    char name[20];

    MUST(mkdir("list", 0755) == 0 && mkdir("list/folder", 0755) == 0 && symlink("none", "list/link") == 0);
    make_file("list/file", "");
    make_file("list/a~b", "");
    make_file("list/Ção", "");
    say_all(__LINE__, "list", dots_too);
    say_all(__LINE__, "list", without_dots);
    say_all(__LINE__, "list/folder/", dots_too);
    CALL(scandir("none", &names, NULL, NULL));
    CALL(scandir("list/file", &names, NULL, NULL));

    CALL(opendir("none") != NULL);
    CALL_TEXT((const char *)opendir("none"));
    CALL_TEXT((const char *)opendir("list/file"));
    CALL_TEXT((const char *)opendir("list/file/"));
    CALL_TEXT((const char *)opendir("list/link"));
    CALL_TEXT((const char *)opendir("/dev/null"));
    CALL_TEXT((const char *)opendir(""));

    MUST((folder = opendir("list")));
    CALL(dirfd(folder));
    CALL(fcntl(dirfd(folder), F_GETFD));
    CALL_TEXT(fstat_text(dirfd(folder)));
    SAY("%d", count_names(folder));
    SAY("%d", count_names(folder));
    rewinddir(folder);
    SAY("%d", count_names(folder));
    make_file("list/more", "");
    rewinddir(folder);
    SAY("%d", count_names(folder));
    CALL(closedir(folder));
    CALL(close(3));

    CALL(number = open("list", O_RDONLY));
    MUST((folder = fdopendir(number)));
    SAY("%d %d", dirfd(folder) == number, count_names(folder));
    CALL(closedir(folder));
    CALL(close(number));
    CALL_TEXT((const char *)fdopendir(number));
    CALL(number = open("list/file", O_RDONLY));
    CALL_TEXT((const char *)fdopendir(number));
    CALL(close(number));

    /* 1,000 names. Each is removed as soon as it is given, as rm -r does, and comes once. */
    MUST(unlink("list/more") == 0 && mkdir("many", 0755) == 0);
    for (int i = 0; i < 1000; i++) {
        snprintf(name, sizeof name, "many/%d", i);
        make_file(name, "");
    }
    MUST((folder = opendir("many")));
    SAY("%d", count_names(folder));
    rewinddir(folder);
    while ((entry = readdir(folder))) {
        if (entry->d_name[0] == '.')
            continue;
        snprintf(name, sizeof name, "many/%.10s", entry->d_name);
        MUST(unlink(name) == 0);
        seen++;
    }
    SAY("%d", seen);
    CALL(closedir(folder));
    CALL(rmdir("many"));

    /* What is created meanwhile may come or not, but what was there comes once. */
    MUST((folder = opendir("list")));
    for (int i = seen = 0; (entry = readdir(folder)); i++) {
        if (entry->d_name[0] != 'n')
            seen++;
        if (i < 10) {
            snprintf(name, sizeof name, "list/n%d", i);
            make_file(name, "");
        }
    }
    SAY("%d", seen);
    CALL(closedir(folder));

    MUST((folder = opendir("list")));
    while ((entry = readdir(folder))) {
        snprintf(name, sizeof name, "list/%.10s", entry->d_name);
        if (entry->d_name[0] != '.')
            MUST(remove(name) == 0);
    }
    CALL(closedir(folder));
    CALL(rmdir("list"));
}

static int compare(void)
{
    umask(022);
    compare_begin();
    looking();
    may_i();
    new_ones();
    creating();
    current();
    links();
    listing();
    return compare_end();
}

/* ---- Only for us ---- */

#ifndef ON_LINUX

static ino_t number_of(const char *path)
{
    struct stat is;

    MUST(stat(path, &is) == 0);
    return is.st_ino;
}

static bool is_type(const char *path, mode_t type)
{
    struct stat is;

    MUST(stat(path, &is) == 0);
    return (is.st_mode & S_IFMT) == type && is.st_uid == 1000 && is.st_gid == 1000 && is.st_ino != 0;
}

/* A card: capitals don't matter, some names can't be, and the numbers stay. */
static int card(void)
{
    struct stat is;
    DIR *folder;
    int file;

    MUST(mkdir("/sd/Folder", 0755) == 0 && mkdir("/sd/folder", 0755) == -1 && errno == EEXIST);
    MUST(chdir("/sd/FOLDER") == 0 && is_same(".", "/sd/folder"));
    make_file("A.txt", "hello");
    MUST(is_same("a.TXT", "/sd/folder/A.txt") && !is_same("a.txt", "."));

    const ino_t number = number_of("A.txt");

    make_file("a.txt", "longer");
    MUST(number_of("A.txt") == number && stat("a.txt", &is) == 0 && is.st_size == 6 && is.st_dev != 0);
    MUST((file = open("a.txt", O_RDONLY)) >= 0 && is_same_open(file, "A.txt") && close(file) == 0);
    for (const char *wrong = ":*?\"<>|"; *wrong; wrong++) {
        const char name[] = { 'a', *wrong, 'b', '\0' };

        MUST(mkdir(name, 0755) == -1 && errno == EINVAL);
        MUST(open(name, O_WRONLY | O_CREAT, 0644) == -1 && errno == EINVAL);
        MUST(symlink("x", name) == -1 && errno == EINVAL);
    }
    MUST(chmod("a.txt", 0555) == 0 && stat("A.TXT", &is) == 0 && is.st_mode == (S_IFREG | 0555));
    MUST(open("a.txt", O_WRONLY) == -1 && errno == EACCES && unlink("a.txt") == 0);
    MUST(symlink("../folder", "link") == 0 && is_same("link", ".") && lstat("link", &is) == 0 && is.st_size == 9);
    MUST((folder = opendir(".")) && count_names(folder) == 3 && closedir(folder) == 0);
    MUST(unlink("link") == 0 && chdir("/") == 0 && rmdir("/sd/folder") == 0);
    return 0;
}

/* The folders that Linux doesn't have, and those of the kernel's own. */
static int places(void)
{
    char own[40], text[PATH_MAX];
    DIR *folder;
    struct dirent *entry;
    struct stat is;
    bool saw_null = false;

    MUST(is_type("/", S_IFDIR) && is_type("/dev", S_IFDIR) && is_type("/rom", S_IFDIR) && is_type("/tmp", S_IFDIR));
    MUST(is_type("/rom/lib", S_IFDIR) && is_type("/rom/lib/posix.1", S_IFREG) && is_type("/lib/posix.1", S_IFREG));
    MUST(is_type("/dev/null", S_IFCHR) && is_type("/dev/random", S_IFCHR) && is_type("/dev/clock", S_IFREG));
    MUST(is_type("/settings", S_IFDIR) && is_type("/proc", S_IFDIR));
    snprintf(own, sizeof own, "/proc/%d", getpid());
    MUST(is_type(own, S_IFDIR));
    strcat(own, "/info");
    MUST(is_type(own, S_IFREG));
    MUST(number_of("/") != number_of("/dev") && number_of("/dev") != number_of("/dev/null"));
    MUST(is_same("/lib/posix.1", "/rom/lib/posix.1") && is_same("/lib", "/rom/lib"));
    MUST(lstat("/lib", &is) == 0 && S_ISLNK(is.st_mode) && is.st_size == 8 && strcmp(link_text("/lib"), "/rom/lib") == 0);
    MUST(realpath("/lib/posix.1", text) && strcmp(text, "/rom/lib/posix.1") == 0);

    MUST(access("/rom/lib/posix.1", R_OK) == 0 && access("/rom/lib/posix.1", W_OK) == -1 && errno == EROFS);
    MUST(access("/lib/posix.1", W_OK) == -1 && errno == EROFS && access("/rom", W_OK) == -1 && errno == EROFS);
    MUST(access("/rom/lib", W_OK) == -1 && errno == EROFS && access("/tmp", W_OK | X_OK) == 0);
    MUST(mkdir("/rom/x", 0755) == -1 && errno == EACCES && mkdir("/rom/lib", 0755) == -1 && errno == EEXIST);
    MUST(unlink("/rom/lib/posix.1") == -1 && errno == EACCES && chmod("/rom/lib/posix.1", 0644) == -1);
    MUST(chdir("/dev/clock") == -1 && errno == ENOTDIR && opendir("/dev/clock") == NULL && errno == ENOTDIR);

    MUST((folder = opendir("/dev")));
    while ((entry = readdir(folder)))
        saw_null |= strcmp(entry->d_name, "null") == 0 && entry->d_type == DT_UNKNOWN && entry->d_ino;
    MUST(saw_null && closedir(folder) == 0);

    /* A name can be longer here than musl has room for, and is left out. */
    for (size_t i = strlen(strcpy(text, "/tmp/names/")), end = i + 2 * 200; i <= end; i++)
        text[i] = i == end ? '\0' : i % 2 ? "\xc3"[0] : "\xa9"[0];
    MUST(mkdir("/tmp/names", 0755) == 0 && mkdir(text, 0755) == 0 && is_type(text, S_IFDIR));
    MUST((folder = opendir("/tmp/names")) && count_names(folder) == 2 && closedir(folder) == 0);
    MUST(rmdir(text) == 0 && rmdir("/tmp/names") == 0);

    /* fchmod finds what is open by its path. */
    make_file("/tmp/one", "");

    int file = open("/tmp/one", O_RDWR);

    MUST(file >= 0 && rename("/tmp/one", "/tmp/two") == 0 && fchmod(file, 0444) == -1 && errno == ENOENT);
    make_file("/tmp/one", "");
    MUST(fchmod(file, 0444) == -1 && errno == ENOENT && access("/tmp/one", W_OK) == 0 && close(file) == 0);
    MUST(unlink("/tmp/one") == 0 && unlink("/tmp/two") == 0);
    return 0;
}

static int64_t uptime(void)
{
    int64_t us;

    MUST(b2h_clock_uptime(&us) == OK);
    return us;
}

/* In the folder `where`: stat and b2h_file_info of a file, and what `ls -l` does with 100. */
static int measure(const char *where)
{
    char name[32], path[64], text[200];
    struct stat is;
    B2hFileInfo info;
    struct dirent *entry;
    DIR *folder;
    int count = 0;

    MUST(chdir(where) == 0 && mkdir("measure", 0755) == 0 && chdir("measure") == 0);
    for (int i = 0; i < 100; i++) {
        snprintf(name, sizeof name, "a-file-%d.txt", i);
        make_file(name, "x");
    }

    const int64_t start = uptime();

    for (int i = 0; i < 100; i++)
        MUST(stat("a-file-50.txt", &is) == 0);

    const int64_t looked = uptime();

    snprintf(path, sizeof path, "%s/measure/a-file-50.txt", where);
    for (int i = 0; i < 100; i++)
        MUST(b2h_file_info(path, &info) == OK);

    const int64_t told = uptime();

    MUST((folder = opendir(".")));
    while (readdir(folder))
        count++;

    const int64_t listed = uptime();

    rewinddir(folder);
    while ((entry = readdir(folder)))
        MUST(lstat(entry->d_name, &is) == 0);

    const int64_t all = uptime();

    MUST(closedir(folder) == 0 && count == 102);
    snprintf(text, sizeof text, "%s: stat %d us, b2h_file_info %d us; 100 names %d us, with lstat of each %d us", where,
             (int)((looked - start) / 100), (int)((told - looked) / 100), (int)(listed - told), (int)(all - listed));
    b2h_log(text);
    for (int i = 0; i < 100; i++) {
        snprintf(name, sizeof name, "a-file-%d.txt", i);
        MUST(unlink(name) == 0);
    }
    MUST(chdir("..") == 0 && rmdir("measure") == 0);
    return 0;
}

#endif

int main(int count, char **args)
{
    if (count < 2)
        return compare();
#ifndef ON_LINUX
    switch (*args[1]) {
    case 'c': return card();
    case 'p': return places();
    case 'm': return measure(args[2]);
    }
#else
    (void)args;
#endif
    return 1;
}
