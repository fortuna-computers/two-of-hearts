/* Files that are open, removed and renamed, and exact dates, on images of each format. fsck says
 * whether each image is right at the end. */
#include "fs/files.h"

#include "../kernel/volume.h"
#include "fs/dates.h"
#include "fs/fat.h"
#include "image.h"

#define SECOND INT64_C(1000000)
#define START (INT64_C(1782000001) * SECOND + 5) /* an odd second */

typedef struct {
    Image image;
    Volume *fat, *volume;
} Card;

static int64_t clock_time = START;

static int64_t now(void)
{
    return clock_time;
}

static void mount(Card *c, const char *name)
{
    image_open(&c->image, name);
    CHECK(fat_mount(&c->image.sectors, &c->fat) == OK);
    CHECK(files_mount(c->fat, "sd", volume_remove, false, &c->volume) == OK);
}

static void unmount(Card *c)
{
    CHECK(files_unmount(c->volume) == OK && fat_finish(c->fat) == OK && fat_unmount(c->fat) == OK);
    image_close(&c->image);
}

static uint64_t free_space(Volume *v)
{
    VolumeInfo info;

    CHECK(volume_info(v, &info) == OK);
    return info.free;
}

static FileInfo info_of(Volume *v, const char *path)
{
    FileInfo info = { 0 };

    CHECK(volume_file_info(v, path, &info) == OK);
    return info;
}

/* The date in a list of this folder. */
static int64_t listed_date(Volume *v, const char *path, const char *name)
{
    static char found[FILE_NAME_SIZE];
    int64_t date = -1;
    FileInfo info;
    Folder *folder;

    CHECK(volume_open_folder(v, path, &folder) == OK);
    while (folder_next(folder, found, &info) == OK && found[0]) {
        CHECK(info.id == 0);
        if (strcmp(found, name) == 0)
            date = info.changed;
    }
    folder_close(folder);
    return date;
}

/* ---- A file with several names ---- */

static void test_other_names(Volume *v, bool is_exfat)
{
    static const char *const names[] = { "A long name.txt", "a LONG name.TXT", "ALONGN~1.TXT" };
    File *file, *other;

    volume_put(v, names[0], "1");
    for (int i = 1; i < (is_exfat ? 2 : 3); i++) {
        CHECK(volume_open(v, names[0], OPEN_READ, &file) == OK);
        CHECK(volume_open(v, names[i], OPEN_WRITE, &other) == OK);
        volume_append(other, "2");
        CHECK(info_of(v, names[0]).size == info_of(v, names[i]).size);
        CHECK(volume_try_open(v, names[i], OPEN_WRITE | OPEN_EMPTY) == OK);
        CHECK(volume_reads(file, ""));
        volume_append(other, "1");
        CHECK(file_close(other) == OK && file_close(file) == OK && volume_has(v, names[0], "1"));
    }

    /* Its folder by another name, and only other capitals. */
    CHECK(volume_create_folder(v, "Folder of files") == OK);
    CHECK(volume_rename(v, names[1], "folder OF files/x") == OK);
    CHECK(volume_open(v, "folder OF files/x", OPEN_WRITE, &file) == OK);
    CHECK(volume_rename(v, is_exfat ? "FOLDER of files" : "FOLDER~1", "Moved") == OK);
    volume_append(file, "2");
    CHECK(volume_rename(v, "MOVED/X", "moved/X") == OK);
    volume_append(file, "3");
    CHECK(volume_reads(file, "123") && volume_has(v, "Moved/x", "123"));
    CHECK(volume_remove(v, "moved/x") == OK && volume_remove(v, "moved") == OK);
    CHECK(volume_reads(file, "123") && file_close(file) == OK);
}

/* ---- REMOVED_FOLDER ---- */

static void check_unreachable(Volume *v, const char *folder)
{
    static const FileChanges changes = { .set_read_only = true, .read_only = true };
    char path[40], target[10];
    FileInfo info;

    snprintf(path, sizeof path, "%s/1", folder);
    for (int i = 0; i < 2; i++) {
        const char *p = i ? path : folder;

        CHECK(volume_file_info(v, p, &info) == ERROR_FILE_NOT_FOUND);
        CHECK(volume_try_open(v, p, OPEN_READ) == ERROR_FILE_NOT_FOUND);
        CHECK(volume_try_open(v, p, OPEN_WRITE) == ERROR_FILE_NOT_FOUND);
        CHECK(volume_try_folder(v, p) == ERROR_FILE_NOT_FOUND);
        CHECK(volume_read_link(v, p, target, sizeof target) == ERROR_FILE_NOT_FOUND);
        CHECK(volume_change(v, p, &changes) == ERROR_FILE_NOT_FOUND);
        CHECK(volume_remove(v, p) == ERROR_FILE_NOT_FOUND);
        CHECK(volume_rename(v, p, "x") == ERROR_FILE_NOT_FOUND);

        Error e = i ? ERROR_FILE_NOT_FOUND : ERROR_FILE_BAD_NAME;
        CHECK(volume_try_open(v, p, OPEN_WRITE | OPEN_CREATE) == e);
        CHECK(volume_try_open(v, p, OPEN_WRITE | OPEN_NEW) == e);
        CHECK(volume_create_folder(v, p) == e && volume_create_link(v, p, "x") == e);
        CHECK(volume_rename(v, "a file", p) == e);
    }
}

static void test_removed_folder(Card *c, bool is_exfat)
{
    static uint8_t data[50000];
    Volume *v = c->volume;
    uint64_t size, before;
    size_t written;
    File *file;
    Card copy;

    volume_put(v, "a file", "x");
    unsigned count = volume_count(v, "", "", &size);
    CHECK(volume_open(v, "large", OPEN_WRITE | OPEN_NEW, &file) == OK);
    CHECK(file_write(file, 0, data, sizeof data, &written) == OK);
    CHECK(volume_remove(v, "large") == OK);
    CHECK(volume_look(c->fat, ".removed") == OK); /* it is there, for who looks below */
    CHECK(volume_count(v, "", ".removed", &size) == count && size == UINT64_MAX);
    check_unreachable(v, ".removed");
    check_unreachable(v, ".REMoved");
    if (!is_exfat)
        check_unreachable(v, "~1.REM"); /* its short name, by FatFs */

    /* The same card after a kill: what was removed is gone, and its space is back. */
    CHECK(file_flush(file) == OK);
    before = free_space(v);
    run("cp card.img copy.img");
    mount(&copy, "copy.img");
    CHECK(volume_count(copy.fat, ".removed", "", &size) == 0);
    CHECK(free_space(copy.volume) >= before + sizeof data && volume_has(copy.volume, "a file", "x"));
    unmount(&copy);
    /* The mark of a card that wasn't finished stays, but nothing else is wrong. */
    run(is_exfat ? "fsck.exfat -n copy.img"
                 : "fsck.fat -n copy.img >found; grep 'copy.img: .* clusters' found && "
                   "! grep -i 'share\\|truncat\\|unused' found");
    run("rm copy.img");

    CHECK(free_space(v) == before && file_close(file) == OK);
    CHECK(free_space(v) >= before + sizeof data);
    CHECK(volume_count(c->fat, ".removed", "", &size) == 0);

    /* A replaced one that nobody has open leaves nothing there. */
    volume_put(v, "a file too", "y");
    CHECK(volume_rename(v, "a file", "a file too") == OK && volume_has(v, "a file too", "x"));
    CHECK(volume_count(c->fat, ".removed", "", &size) == 0);
    CHECK(volume_remove(v, "a file too") == OK);
}

/* ---- Dates ---- */

static void test_dates(Card *c)
{
    static const FileChanges date = { .set_changed = true, .changed = START + 5 * SECOND };
    static const FileChanges mark = { .set_executable = true, .executable = true };
    Volume *v = c->volume;
    FileInfo info;
    File *file;

    CHECK(volume_create_folder(v, "dates") == OK && info_of(v, "dates").changed == START);
    volume_put(v, "dates/a", "a");
    clock_time += 10;
    volume_put(v, "dates/b", "b");
    clock_time += 10;
    CHECK(volume_create_link(v, "dates/link", "a") == OK);
    CHECK(info_of(v, "dates/a").changed == START && info_of(v, "dates/b").changed == START + 10);
    CHECK(listed_date(v, "dates", "a") == START && listed_date(v, "dates", "b") == START + 10);
    CHECK(listed_date(v, "dates", "link") == START + 20);
    CHECK(listed_date(v, "", "dates") == START);

    /* It is the one of the change, not of when it was saved. */
    CHECK(volume_open(v, "dates/a", OPEN_WRITE, &file) == OK);
    volume_append(file, "a");
    clock_time += 60 * SECOND;
    CHECK(info_of(v, "dates/a").changed == START + 20);
    CHECK(listed_date(v, "dates", "a") == START + 20);
    clock_time += 60 * SECOND;
    CHECK(file_close(file) == OK && info_of(v, "dates/a").changed == START + 20);
    CHECK(listed_date(v, "dates", "a") == START + 20);

    CHECK(volume_rename(v, "dates/a", "dates/c") == OK && volume_change(v, "dates/c", &mark) == OK);
    CHECK(info_of(v, "dates/c").changed == START + 20 && info_of(v, "dates/c").executable);
    volume_put(v, "dates/a", "new"); /* perhaps where the other one was */
    CHECK(info_of(v, "dates/a").changed == clock_time);
    CHECK(listed_date(v, "dates", "c") == START + 20);
    CHECK(volume_remove(v, "dates/a") == OK);

    /* A date that somebody gave is the card's, also while the file is open. */
    CHECK(volume_open(v, "dates/c", OPEN_WRITE, &file) == OK);
    volume_append(file, "a");
    CHECK(volume_change(v, "dates/c", &date) == OK);
    int64_t on_card = info_of(v, "dates/c").changed;
    CHECK(on_card != date.changed && on_card / (2 * SECOND) == date.changed / (2 * SECOND));
    CHECK(file_info(file, &info) == OK && info.changed == on_card && file_close(file) == OK);
    CHECK(info_of(v, "dates/c").changed == on_card && listed_date(v, "dates", "c") == on_card);

    CHECK(volume_remove(v, "dates/b") == OK && volume_remove(v, "dates/c") == OK);
    CHECK(volume_remove(v, "dates/link") == OK && volume_remove(v, "dates") == OK);
    clock_time = START;
}

/* 513 files: only the first is forgotten. The table is the same for all formats. */
static void test_many_dates(Card *c)
{
    Volume *v = c->volume;
    char path[40];

    CHECK(volume_create_folder(v, "dates") == OK);
    for (int i = 0; i < 513; i++) {
        clock_time += 2 * SECOND;
        snprintf(path, sizeof path, "dates/many%d", i);
        volume_put(v, path, "");
    }
    for (int i = 0; i < 513; i++) {
        int64_t expected = START + (i + 1) * 2 * SECOND;

        snprintf(path, sizeof path, "dates/many%d", i);
        CHECK((info_of(v, path).changed == expected) == (i > 0));
        CHECK(i % 200 || (listed_date(v, "dates", path + 6) == expected) == (i > 0));
        CHECK(volume_remove(v, path) == OK);
    }
    CHECK(volume_remove(v, "dates") == OK);
    clock_time = START;
}

/* ---- Errors of the disk ---- */

/* Replacing one open file by another, with one write that fails, each time a later one. */
static void test_write_errors(Card *c)
{
    Volume *v = c->volume;
    File *old, *new;
    Error e = ERROR_DISK_DAMAGED;
    unsigned failing;

    for (failing = 1; e != OK && failing < 100; failing++) {
        char from[20], to[20];

        snprintf(from, sizeof from, "from%u", failing); /* a failed one may leave anything */
        snprintf(to, sizeof to, "to%u", failing);
        volume_put(v, to, "old");
        volume_put(v, from, "new");
        CHECK(volume_open(v, to, OPEN_WRITE, &old) == OK);
        CHECK(volume_open(v, from, OPEN_WRITE, &new) == OK);
        volume_append(old, "1");
        volume_append(new, "2");
        c->image.failing_write = c->image.writes + failing;
        e = volume_rename(v, from, to);
        c->image.failing_write = 0;
        CHECK(e == OK || e == ERROR_DISK_DAMAGED);
        /* Neither is lost, whatever failed. */
        CHECK(volume_reads(old, "old1") && volume_reads(new, "new2"));
        CHECK(volume_has(v, to, e == OK ? "new2" : "old1"));
        if (e != OK)
            CHECK(volume_has(v, from, "new2"));
        CHECK(file_close(old) == OK && file_close(new) == OK);
    }
    CHECK(e == OK && failing > 4);
}

/* The same with a file that is only renamed. In the end fsck may find lost space, but no space that
 * two files use. */
static void test_rename_errors(Card *c)
{
    Error e = ERROR_DISK_DAMAGED;
    unsigned failing;

    CHECK(volume_create_folder(c->volume, "folder") == OK);
    for (failing = 1; e != OK && failing < 100; failing++) {
        volume_put(c->volume, "renamed", "text");
        c->image.failing_write = c->image.writes + failing;
        e = volume_rename(c->volume, "renamed", "folder/a new and longer name");
        c->image.failing_write = 0;
        CHECK(volume_look(c->volume, e == OK ? "renamed" : "folder/a new and longer name") ==
              ERROR_FILE_NOT_FOUND);
        CHECK(volume_has(c->volume, e == OK ? "folder/a new and longer name" : "renamed", "text"));
    }
    CHECK(e == OK && failing > 2);
}

static void test_format(const char *size, const char *make, bool is_exfat, bool many_dates)
{
    Card c;

    run("truncate -s %s card.img && %s card.img", size, make);
    mount(&c, "card.img");
    volume_test_opening(c.volume);
    volume_test_card_names(c.volume);
    volume_test_names(c.volume);
    volume_test_changes(c.volume);
    volume_test_open_files(c.volume);
    test_other_names(c.volume, is_exfat);
    test_removed_folder(&c, is_exfat);
    test_dates(&c);
    if (many_dates)
        test_many_dates(&c);
    volume_test_full(c.volume);
    unmount(&c);
    run(is_exfat ? "fsck.exfat -n card.img" : "fsck.fat -n card.img");
    mount(&c, "card.img");
    volume_test_changed(c.volume);
    test_write_errors(&c); /* last: a failed write may leave lost clusters */
    test_rename_errors(&c);
    unmount(&c);
    if (!is_exfat)
        run("! fsck.fat -n card.img | grep -i 'share clusters'");
    run("rm card.img");
}

void kernel_main(void)
{
    images_begin();
    dates_init();
    volume_set_clock(now, 0);
    test_format("8M", "mkfs.fat -F 12 -s 8", false, true);
    test_format("20M", "mkfs.fat -F 16", false, false);
    test_format("40M", "mkfs.fat -F 32 -s 1", false, false);
    test_format("20M", "mkfs.exfat", true, false);
    images_end();
    test_end();
}
