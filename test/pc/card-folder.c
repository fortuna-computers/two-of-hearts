/* The emulator's SD card as a folder of the PC, through fs: the shared tests, and then what Linux
 * sees of it, and what it sees of what the PC does in the folder. */
#include "fs.h"

#include <errno.h>
#include <limits.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>

#define VOLUME_FROM_LINUX
#include "../kernel/volume.h"
#include "image.h"
#include "log.h"
#include "pc.h"
#include "resolver.h"

#define SECOND INT64_C(1000000)
#define DATE (INT64_C(1500000000) * SECOND + 123457) /* no card could keep it */

static int64_t clock_time = DATE;
static Volume *sd;

static int64_t now(void)
{
    return clock_time;
}

/* ---- What Linux sees ---- */

/* Good until the second call after this one. */
static const char *path_on_pc(const char *path)
{
    static char wholes[2][PATH_MAX];
    static unsigned count;
    char *whole = wholes[count++ % 2];

    snprintf(whole, PATH_MAX, "%s/sd/%s", folder, path);
    return whole;
}

static struct stat stat_on_pc(const char *path)
{
    struct stat s = { 0 };

    CHECK(lstat(path_on_pc(path), &s) == 0);
    return s;
}

static bool is_on_pc(const char *path)
{
    struct stat s;

    return lstat(path_on_pc(path), &s) == 0;
}

static int64_t date_on_pc(const char *path)
{
    struct stat s = stat_on_pc(path);

    return s.st_mtim.tv_sec * SECOND + s.st_mtim.tv_nsec / 1000;
}

static mode_t mode_on_pc(const char *path)
{
    return stat_on_pc(path).st_mode & 07777;
}

static void write_on_pc(const char *path, const char *text)
{
    FILE *file = fopen(path_on_pc(path), "w");

    CHECK(file && fputs(text, file) >= 0 && fclose(file) == 0);
}

static bool has_on_pc(const char *path, const char *text)
{
    char data[200];
    FILE *file = fopen(path_on_pc(path), "r");
    size_t size = file ? fread(data, 1, sizeof data, file) : 0;

    if (file)
        fclose(file);
    return file && size == strlen(text) && memcmp(data, text, size) == 0;
}

static int count_in_log(const char *text)
{
    static char log[64 * 1024 + 1];
    int count = 0;

    log[log_read(log, sizeof log - 1)] = '\0';
    for (const char *at = log; (at = strstr(at, text)); at++)
        count++;
    return count;
}

static FileInfo info_of(const char *path)
{
    FileInfo info = { 0 };

    CHECK(volume_file_info(sd, path, &info) == OK);
    return info;
}

/* ---- Tests ---- */

static void test_shared(void)
{
    volume_put_content(sd);
    volume_test_content(sd);
    volume_test_paths(sd);
    volume_test_card_paths(sd);
    volume_test_list(sd, "", 0);
    volume_test_list(sd, "folder", 0);
    volume_test_list(sd, "folder/deeper", 0);
    volume_test_list(sd, "folder/nothing", 0);
    volume_test_card_names(sd);
    volume_test_opening(sd);
    volume_test_writing(sd);
    volume_test_names(sd);
    volume_test_changes(sd);
    volume_test_open_files(sd);
    volume_test_appends(sd);
}

static void test_info(void)
{
    VolumeInfo info;

    CHECK(volume_info(sd, &info) == OK && strcmp(info.name, "sd") == 0);
    CHECK(strcmp(info.format, "folder") == 0 && !info.read_only);
    CHECK(info.size > 0 && info.free > 0 && info.free <= info.size);
}

static void test_on_pc(void)
{
    static const FileChanges date = { .set_changed = true, .changed = -5 * SECOND / 2 };
    char target[100];
    ssize_t length;
    size_t written;
    File *file;

    length = readlink(path_on_pc("folder/link up"), target, sizeof target);
    CHECK(length == 9 && memcmp(target, "../folder", 9) == 0);
    CHECK((mode_on_pc("program") & 0700) == 0700 && (mode_on_pc("kept.txt") & 0222) == 0);
    CHECK((mode_on_pc("one") & 0700) == 0600);

    /* Everything gets the emulator's date, not the PC's. */
    clock_time = DATE + 1;
    CHECK(volume_create_folder(sd, "pc") == OK && volume_create_link(sd, "pc/link", "x") == OK);
    CHECK(date_on_pc("pc/link") == DATE + 1);
    clock_time = DATE + 2;
    CHECK(volume_create_folder(sd, "pc/folder") == OK && date_on_pc("pc/folder") == DATE + 2);
    CHECK(volume_open(sd, "pc/file", OPEN_WRITE | OPEN_NEW, &file) == OK);
    CHECK(date_on_pc("pc/file") == DATE + 2);
    clock_time = DATE + 3;
    CHECK(file_write(file, 0, "text", 4, &written) == OK && has_on_pc("pc/file", "text"));
    CHECK(date_on_pc("pc/file") == DATE + 3);
    clock_time = DATE + 4;
    volume_append(file, " more");
    CHECK(has_on_pc("pc/file", "text more") && date_on_pc("pc/file") == DATE + 4);
    clock_time = DATE + 5;
    CHECK(file_set_size(file, 2) == OK && has_on_pc("pc/file", "te"));
    CHECK(date_on_pc("pc/file") == DATE + 5 && file_close(file) == OK);
    clock_time = DATE + 6;
    CHECK(volume_try_open(sd, "pc/file", OPEN_WRITE | OPEN_EMPTY) == OK && has_on_pc("pc/file", ""));
    CHECK(date_on_pc("pc/file") == DATE + 6 && info_of("pc/file").changed == DATE + 6);
    CHECK(volume_change(sd, "pc/file", &date) == OK); /* before 1970 */
    CHECK(date_on_pc("pc/file") == date.changed && info_of("pc/file").changed == date.changed);
}

static void test_marks(void)
{
    static const FileChanges marks[] = {
        { .set_executable = true, .executable = true }, { .set_executable = true },
        { .set_read_only = true, .read_only = true },   { .set_read_only = true },
    };
    static const mode_t modes[] = { 0754, 0644, 0444, 0644 };

    volume_put(sd, "pc/marks", "text");
    CHECK(chmod(path_on_pc("pc/marks"), 0644) == 0);
    CHECK(volume_change(sd, "pc/marks", &marks[0]) == OK && mode_on_pc("pc/marks") == 0755);
    CHECK(volume_change(sd, "pc/marks", &marks[1]) == OK && mode_on_pc("pc/marks") == 0644);
    CHECK(chmod(path_on_pc("pc/marks"), 0664) == 0);
    CHECK(volume_change(sd, "pc/marks", &marks[2]) == OK && mode_on_pc("pc/marks") == 0444);
    CHECK(volume_change(sd, "pc/marks", &marks[3]) == OK && mode_on_pc("pc/marks") == 0644);
    CHECK(chmod(path_on_pc("pc/marks"), 0640) == 0);
    CHECK(volume_change(sd, "pc/marks", &marks[0]) == OK && mode_on_pc("pc/marks") == 0750);
    for (size_t i = 0; i < sizeof modes / sizeof modes[0]; i++) {
        CHECK(volume_change(sd, "pc/link", &marks[i]) == ERROR_NOT_SUPPORTED);
        CHECK(chmod(path_on_pc("pc/marks"), modes[i]) == 0);
        CHECK(info_of("pc/marks").executable == (i == 0) &&
              info_of("pc/marks").read_only == (i == 2));
    }
    CHECK(volume_remove(sd, "pc/marks") == OK);
}

static void test_sizes(void)
{
    static uint8_t zeros[10000], data[10000];
    VolumeInfo info;
    size_t done;
    File *file;

    CHECK(volume_info(sd, &info) == OK);
    CHECK(volume_open(sd, "pc/sizes", OPEN_WRITE | OPEN_NEW, &file) == OK);
    volume_append(file, "text");
    CHECK(file_write(file, 2 * info.size, "x", 1, &done) == ERROR_FILE_NO_SPACE && done == 0);
    CHECK(file_set_size(file, 2 * info.size) == ERROR_FILE_NO_SPACE);
    CHECK(file_write(file, INT64_MAX, "x", 1, &done) == ERROR_FILE_TOO_BIG && done == 0);
    CHECK(file_write(file, UINT64_MAX, "x", 1, &done) == ERROR_FILE_TOO_BIG && done == 0);
    CHECK(file_set_size(file, UINT64_MAX) == ERROR_FILE_TOO_BIG);
    CHECK(volume_reads(file, "text"));
    CHECK(file_write(file, 4 + sizeof zeros, "end", 3, &done) == OK && done == 3);
    CHECK(file_read(file, 4, data, sizeof data, &done) == OK && done == sizeof data &&
          memcmp(data, zeros, sizeof data) == 0);
    CHECK(file_close(file) == OK && volume_remove(sd, "pc/sizes") == OK);
}

/* How many things the list of "pc/capitals" has, and which of them has this name. */
static unsigned count_capitals(const char *name, bool *found)
{
    uint64_t size;
    unsigned count = volume_count(sd, "pc/capitals", name, &size);

    *found = size != UINT64_MAX;
    return count;
}

static void test_capitals(void)
{
    bool found;
    File *file;

    CHECK(volume_create_folder(sd, "pc/capitals") == OK);
    volume_put(sd, "pc/capitals/AÇÃO.txt", "1");
    CHECK(volume_has(sd, "PC/Capitals/ação.TXT", "1"));
    CHECK(info_of("pc/capitals/ação.txt").id == info_of("pc/capitals/AÇÃO.txt").id);
    CHECK(volume_try_open(sd, "pc/capitals/ação.txt", OPEN_WRITE | OPEN_NEW) == ERROR_FILE_EXISTS);
    CHECK(volume_create_folder(sd, "pc/CAPITALS") == ERROR_FILE_EXISTS);
    volume_put(sd, "pc/capitals/ação.txt", "2"); /* the same file, which keeps its name */
    CHECK(has_on_pc("pc/capitals/AÇÃO.txt", "2") && !is_on_pc("pc/capitals/ação.txt"));

    /* Only other capitals, also while it is open. */
    CHECK(volume_open(sd, "pc/capitals/ação.txt", OPEN_WRITE, &file) == OK);
    CHECK(volume_rename(sd, "pc/capitals/ação.txt", "pc/capitals/Ação.txt") == OK);
    CHECK(!is_on_pc("pc/capitals/AÇÃO.txt") && has_on_pc("pc/capitals/Ação.txt", "2"));
    volume_append(file, "3");
    CHECK(file_close(file) == OK && volume_has(sd, "pc/capitals/AÇÃO.txt", "23"));
    CHECK(volume_rename(sd, "pc/capitals", "pc/Capitals") == OK && is_on_pc("pc/Capitals"));
    CHECK(volume_rename(sd, "pc/Capitals", "pc/capitals") == OK && !is_on_pc("pc/Capitals"));

    /* What replaces a file gets the name that was asked for. */
    volume_put(sd, "pc/capitals/new", "new");
    CHECK(volume_rename(sd, "pc/capitals/new", "pc/capitals/AÇÃO.TXT") == OK);
    CHECK(has_on_pc("pc/capitals/AÇÃO.TXT", "new") && count_capitals("AÇÃO.TXT", &found) == 1);
    CHECK(volume_remove(sd, "pc/capitals/ação.txt") == OK && count_capitals("", &found) == 0);

    /* Two files, which only the PC can make: each has its exact name, and a list has the first. */
    write_on_pc("pc/capitals/two", "small");
    write_on_pc("pc/capitals/TWO", "large");
    CHECK(count_capitals("TWO", &found) == 1 && found);
    CHECK(count_capitals("two", &found) == 1 && !found);
    CHECK(volume_has(sd, "pc/capitals/two", "small") && volume_has(sd, "pc/capitals/TWO", "large"));
    CHECK(volume_has(sd, "pc/capitals/Two", "large"));
    CHECK(info_of("pc/capitals/two").id != info_of("pc/capitals/TWO").id);
    CHECK(count_in_log("\"two\" isn't in lists: \"TWO\" differs") == 1);
    CHECK(volume_rename(sd, "pc/capitals/two", "pc/capitals/TWO") == OK); /* replaces it */
    CHECK(has_on_pc("pc/capitals/TWO", "small") && !is_on_pc("pc/capitals/two"));
    CHECK(volume_remove(sd, "pc/capitals/two") == OK && volume_remove(sd, "pc/capitals") == OK);
}

/* Links that lead out of the folder: at the end and in the middle, nobody follows them. */
static void test_links(void)
{
    static const char *const links[] = { "pc/out", "pc/up" };
    static const FileChanges date = { .set_changed = true, .changed = DATE };
    char path[40];

    run("mkdir outside && echo secret >outside/file && ln -s $PWD/outside sd/pc/out && "
        "ln -s ../../outside sd/pc/up && ln -s ../../outside/file sd/pc/file-out");
    for (size_t i = 0; i < 2; i++) {
        snprintf(path, sizeof path, "%s/file", links[i]);
        CHECK(volume_is(sd, links[i], FILE_LINK) && volume_look(sd, path) == ERROR_FILE_IS_LINK);
        CHECK(volume_try_folder(sd, links[i]) == ERROR_FILE_IS_LINK);
        CHECK(volume_try_open(sd, path, OPEN_READ) == ERROR_FILE_IS_LINK);
        CHECK(volume_try_open(sd, path, OPEN_WRITE | OPEN_CREATE) == ERROR_FILE_IS_LINK);
        CHECK(volume_create_folder(sd, path) == ERROR_FILE_IS_LINK);
        CHECK(volume_create_link(sd, path, "x") == ERROR_FILE_IS_LINK);
        CHECK(volume_change(sd, path, &date) == ERROR_FILE_IS_LINK);
        CHECK(volume_remove(sd, path) == ERROR_FILE_IS_LINK);
        CHECK(volume_rename(sd, path, "pc/x") == ERROR_FILE_IS_LINK);
        CHECK(volume_rename(sd, "pc/file", path) == ERROR_FILE_IS_LINK);
    }
    CHECK(volume_try_open(sd, "pc/file-out", OPEN_READ) == ERROR_FILE_IS_LINK);
    CHECK(volume_try_open(sd, "pc/file-out", OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY) ==
          ERROR_FILE_IS_LINK);
    CHECK(volume_change(sd, "pc/file-out", &date) == OK && date_on_pc("pc/file-out") == DATE);
    CHECK(volume_remove(sd, "pc/file-out") == OK && volume_remove(sd, "pc/out") == OK &&
          volume_remove(sd, "pc/up") == OK);
    run("[ \"$(ls outside)\" = file ] && grep -qx secret outside/file && "
        "[ $(stat -c %%Y outside/file) -gt 1600000000 ]");
}

static void make_socket(const char *name)
{
    struct sockaddr_un address = { .sun_family = AF_UNIX };
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);

    snprintf(address.sun_path, sizeof address.sun_path, "%s/sd/%s", folder, name);
    CHECK(fd >= 0 && bind(fd, (struct sockaddr *)&address, sizeof address) == 0);
    close(fd);
}

static void test_hidden(void)
{
    static const char *const special[] = { "pc/hidden/fifo", "pc/hidden/socket" };
    uint64_t size;

    CHECK(volume_create_folder(sd, "pc/hidden") == OK);
    write_on_pc("pc/hidden/a:b", "x");
    write_on_pc("pc/hidden/a.", "x");
    write_on_pc("pc/hidden/\xff\xfe", "x");
    CHECK(mkfifo(path_on_pc("pc/hidden/fifo"), 0600) == 0);
    make_socket("pc/hidden/socket");
    for (int i = 0; i < 2; i++)
        CHECK(volume_count(sd, "pc/hidden", "", &size) == 0);
    CHECK(count_in_log("\"a:b\" can't be used: a card can't have this name") == 1);
    CHECK(count_in_log("\"a.\" can't be used: ") == 1);
    CHECK(count_in_log("\"?\?\" can't be used: ") == 1);

    CHECK(volume_look(sd, "pc/hidden/a:b") == ERROR_FILE_BAD_NAME);
    CHECK(volume_look(sd, "pc/hidden/a.") == ERROR_FILE_NOT_FOUND);
    CHECK(volume_look(sd, "pc/hidden/\xff\xfe") == ERROR_FILE_BAD_NAME);
    for (size_t i = 0; i < 2; i++) {
        const char *path = special[i];

        CHECK(volume_look(sd, path) == ERROR_FILE_NOT_FOUND);
        CHECK(volume_try_open(sd, path, OPEN_READ) == ERROR_FILE_NOT_FOUND);
        CHECK(volume_try_open(sd, path, OPEN_WRITE) == ERROR_FILE_NOT_FOUND);
        CHECK(volume_try_open(sd, path, OPEN_WRITE | OPEN_CREATE) == ERROR_FILE_EXISTS);
        CHECK(volume_try_open(sd, path, OPEN_WRITE | OPEN_NEW) == ERROR_FILE_EXISTS);
        CHECK(volume_create_folder(sd, path) == ERROR_FILE_EXISTS);
        CHECK(volume_create_link(sd, path, "x") == ERROR_FILE_EXISTS);
        CHECK(volume_remove(sd, path) == ERROR_FILE_NOT_FOUND);
        CHECK(volume_rename(sd, path, "pc/x") == ERROR_FILE_NOT_FOUND);
        CHECK(volume_rename(sd, "pc/file", path) == ERROR_FILE_EXISTS);
        CHECK(is_on_pc(path));
    }
    CHECK(volume_create_folder(sd, "pc/hidden/FIFO") == ERROR_FILE_EXISTS);
    CHECK(count_in_log("\"fifo\" can't be used: not a file") == 1);
    CHECK(count_in_log("\"socket\" can't be used: not a file") == 1);

    /* It isn't empty, though nothing is seen in it. */
    CHECK(volume_remove(sd, "pc/hidden") == ERROR_FILE_NOT_EMPTY);
    CHECK(volume_create_folder(sd, "pc/replacing") == OK);
    CHECK(volume_rename(sd, "pc/replacing", "pc/hidden") == ERROR_FILE_NOT_EMPTY);
    CHECK(is_on_pc("pc/hidden/a:b") && volume_remove(sd, "pc/replacing") == OK);
    run("rm -r sd/pc/hidden");
}

/* Someone else works in the folder. */
static void test_changed_outside(void)
{
    FileInfo info;
    File *file;

    write_on_pc("pc/outside", "one");
    CHECK(volume_has(sd, "pc/outside", "one"));
    write_on_pc("pc/outside", "one two");
    CHECK(volume_has(sd, "pc/outside", "one two"));
    run("touch -d @1400000000.5 sd/pc/outside");
    CHECK(info_of("pc/outside").changed == INT64_C(1400000000) * SECOND + SECOND / 2);
    CHECK(unlink(path_on_pc("pc/outside")) == 0);
    CHECK(volume_look(sd, "pc/outside") == ERROR_FILE_NOT_FOUND);

    /* The same while it is open. */
    write_on_pc("pc/outside", "one");
    CHECK(volume_open(sd, "pc/outside", OPEN_WRITE, &file) == OK);
    write_on_pc("pc/outside", "one two");
    CHECK(volume_reads(file, "one two"));
    run("touch -d @1400000000.5 sd/pc/outside");
    CHECK(file_info(file, &info) == OK &&
          info.changed == INT64_C(1400000000) * SECOND + SECOND / 2);
    /* As editors save: another file takes its name, and who had the old one open keeps it. */
    write_on_pc("pc/outside.new", "other");
    run("mv sd/pc/outside.new sd/pc/outside");
    volume_append(file, " three");
    CHECK(volume_reads(file, "one two three") && volume_has(sd, "pc/outside", "other"));
    CHECK(unlink(path_on_pc("pc/outside")) == 0 && volume_reads(file, "one two three"));
    CHECK(volume_look(sd, "pc/outside") == ERROR_FILE_NOT_FOUND && file_close(file) == OK);
}

static void test_hard_links(void)
{
    volume_put(sd, "pc/first", "text");
    CHECK(link(path_on_pc("pc/first"), path_on_pc("pc/folder/second")) == 0);
    CHECK(info_of("pc/first").id == info_of("pc/folder/second").id);
    CHECK(volume_rename(sd, "pc/first", "pc/folder/second") == OK);
    CHECK(!is_on_pc("pc/first") && has_on_pc("pc/folder/second", "text"));
    CHECK(link(path_on_pc("pc/folder/second"), path_on_pc("pc/folder/third")) == 0);
    CHECK(volume_rename(sd, "pc/folder/second", "pc/folder/THIRD") == OK);
    CHECK(!is_on_pc("pc/folder/second") && !is_on_pc("pc/folder/third"));
    CHECK(has_on_pc("pc/folder/THIRD", "text") && volume_remove(sd, "pc/folder/third") == OK);
}

static void test_removed(void)
{
    File *file;

    volume_put(sd, "pc/removed", "text");
    CHECK(volume_open(sd, "pc/removed", OPEN_READ, &file) == OK);
    CHECK(volume_remove(sd, "pc/removed") == OK && !is_on_pc("pc/removed"));
    run("[ $(ls sd/.removed | wc -l) = 1 ]");
    CHECK(volume_reads(file, "text") && file_close(file) == OK);
    run("[ $(ls sd/.removed | wc -l) = 0 ]");
}

static void test_second(void)
{
    const char *reason = "";

    CHECK(card_folder_open(path_on_pc(""), &reason) == NULL);
    CHECK(strcmp(reason, "already in use by another emulator") == 0);
    CHECK(card_folder_open(path_on_pc("none"), &reason) == NULL);
    CHECK(strcmp(reason, strerror(ENOENT)) == 0);
    CHECK(card_folder_open(path_on_pc("one"), &reason) == NULL);
    CHECK(strcmp(reason, strerror(ENOTDIR)) == 0);
}

/* A folder that this user can't write to. Directly, since fs has only one added volume. */
static void test_read_only(void)
{
    static const FileChanges date = { .set_changed = true, .changed = DATE };
    static char path[100];
    const char *reason;
    VolumeInfo info;
    uint64_t size;

    if (geteuid() == 0) /* who may write to everything */
        return;
    run("mkdir closed && echo text >closed/file && chmod 500 closed");
    snprintf(path, sizeof path, "%s/closed", folder);
    Volume *v = card_folder_open(path, &reason);
    CHECK(v != NULL);
    if (!v)
        return;
    CHECK(volume_info(v, &info) == OK && info.read_only);
    CHECK(volume_has(v, "file", "text\n") && volume_count(v, "", "file", &size) == 1);
    CHECK(volume_try_open(v, "file", OPEN_WRITE) == ERROR_FILE_READ_ONLY);
    CHECK(volume_try_open(v, "new", OPEN_WRITE | OPEN_CREATE) == ERROR_FILE_READ_ONLY);
    CHECK(volume_create_folder(v, "new") == ERROR_FILE_READ_ONLY);
    CHECK(volume_create_link(v, "new", "x") == ERROR_FILE_READ_ONLY);
    CHECK(volume_change(v, "file", &date) == ERROR_FILE_READ_ONLY);
    CHECK(volume_remove(v, "file") == ERROR_FILE_READ_ONLY);
    CHECK(volume_rename(v, "file", "new") == ERROR_FILE_READ_ONLY);
    run("chmod 700 closed");

    /* A folder with the mark: unlike on a card, what it has can't change either. */
    CHECK(volume_create_folder(sd, "pc/marked") == OK);
    CHECK(volume_change(sd, "pc/marked", &(FileChanges){ .set_read_only = true, .read_only = true })
          == OK);
    CHECK(volume_create_folder(sd, "pc/marked/new") == ERROR_FILE_READ_ONLY);
    CHECK(volume_remove(sd, "pc/marked") == ERROR_FILE_READ_ONLY);
    CHECK(volume_change(sd, "pc/marked", &(FileChanges){ .set_read_only = true }) == OK);
    CHECK(volume_remove(sd, "pc/marked") == OK);
}

void kernel_main(void)
{
    const char *reason = "";

    images_begin();
    run("mkdir sd");
    volume_set_clock(now, 0);
    Volume *below = card_folder_open(path_on_pc(""), &reason);
    CHECK(below != NULL);
    if (!below)
        test_end();
    fs_add_volume(below);
    resolver_init();
    fs_init();
    drivers_start(platform_drivers);
    fs_start();
    sd = fs_next(NULL);
    CHECK(sd != NULL);
    if (!sd)
        test_end();
    test_shared();
    test_info();
    test_on_pc();
    test_marks();
    test_sizes();
    test_capitals();
    test_links();
    test_hidden();
    test_changed_outside();
    test_hard_links();
    test_removed();
    test_second();
    test_read_only();
    fs_stop();
    drivers_stop();
    images_end();
    test_end();
}
