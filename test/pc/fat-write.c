/* The FAT code writing, on images of each format made by the PC's tools. After each group of tests
 * fsck says whether the image is right. */
#include "fs/fat.h"

#include "../kernel/volume.h"
#include "ff.h"
#include "fs/fat-date.h"
#include "image.h"

typedef struct {
    Image image;
    Volume *volume;
    const char *check;
} Written;

static bool mount_written(Written *w)
{
    image_open(&w->image, "written.img");
    CHECK(fat_mount(&w->image.sectors, &w->volume) == OK);
    return w->volume != NULL;
}

/* On a card full of 0xFF, so that what was there shows. */
static bool make_written(Written *w, const char *size, const char *make, const char *check)
{
    w->check = check;
    run("head -c %s /dev/zero | tr '\\0' '\\377' >written.img && %s written.img", size, make);
    return mount_written(w);
}

static void end_written(Written *w)
{
    CHECK(fat_finish(w->volume) == OK && fat_unmount(w->volume) == OK);
    image_close(&w->image);
    run("%s written.img", w->check);
}

/* What is on the card is right, and the same after mounting it again. */
static bool check_written(Written *w)
{
    end_written(w);
    return mount_written(w);
}

static void test_other_names(Volume *v, bool is_exfat)
{
    char name[FILE_NAME_SIZE];
    bool found = false;
    FileInfo info;
    Folder *root;

    volume_put(v, "Some long name.txt", "1");
    CHECK(volume_rename(v, "Some long name.txt", "SOME long NAME.txt") == OK);
    CHECK(volume_has(v, "some long name.txt", "1"));
    CHECK(volume_open_folder(v, "", &root) == OK);
    while (folder_next(root, name, &info) == OK && name[0])
        found |= strcmp(name, "SOME long NAME.txt") == 0;
    CHECK(found);
    folder_close(root);
    CHECK(volume_try_open(v, "some LONG name.txt", OPEN_WRITE | OPEN_NEW) == ERROR_FILE_EXISTS);

    CHECK(volume_create_folder(v, "Folder of mine") == OK);
    CHECK(volume_rename(v, "Folder of mine", "FOLDER OF MINE/x") == ERROR_BAD_REQUEST);
    if (!is_exfat) {
        CHECK(volume_rename(v, "Folder of mine", "FOLDER~1/x") == ERROR_BAD_REQUEST);
        CHECK(volume_rename(v, "FOLDER~1", "FOLDER~1") == OK); /* keeps the long name */
        CHECK(volume_look(v, "Folder of mine") == OK);
        CHECK(volume_rename(v, "FOLDER~1", "folder OF mine") == OK);
        CHECK(volume_is(v, "Folder of mine", FILE_FOLDER));
    }
}

/* The main folder of FAT12 and FAT16 has a fixed size. */
static void test_full_main_folder(Volume *v)
{
    char path[40];
    unsigned count = 0;
    Error e;

    do {
        snprintf(path, sizeof path, "main folder %u", count++);
        e = volume_try_open(v, path, OPEN_WRITE | OPEN_NEW);
    } while (e == OK && count < 1000);
    CHECK(e == ERROR_FILE_NO_SPACE);
    CHECK(volume_create_folder(v, path) == ERROR_FILE_NO_SPACE);
    CHECK(volume_create_link(v, path, "x") == ERROR_FILE_NO_SPACE);
    CHECK(volume_rename(v, "changes/emptied", path) == ERROR_FILE_NO_SPACE);
    CHECK(volume_look(v, "changes/emptied") == OK && volume_look(v, path) == ERROR_FILE_NOT_FOUND);
    while (--count > 0) {
        snprintf(path, sizeof path, "main folder %u", count - 1);
        CHECK(volume_remove(v, path) == OK);
    }
}

static void test_read_only_card(Written *w)
{
    static const FileChanges date = { .set_changed = true };
    static const FileChanges mark = { .set_read_only = true };
    Volume *v = w->volume;
    unsigned writes = w->image.writes;

    w->image.sectors.read_only = true;
    CHECK(volume_try_open(v, "changes/emptied", OPEN_READ) == OK);
    CHECK(volume_try_open(v, "changes/emptied", OPEN_WRITE) == ERROR_FILE_READ_ONLY);
    CHECK(volume_try_open(v, "changes/emptied", OPEN_WRITE | OPEN_EMPTY) == ERROR_FILE_READ_ONLY);
    CHECK(volume_try_open(v, "new", OPEN_WRITE | OPEN_CREATE) == ERROR_FILE_READ_ONLY);
    CHECK(volume_try_open(v, "new", OPEN_WRITE | OPEN_NEW) == ERROR_FILE_READ_ONLY);
    CHECK(volume_create_folder(v, "new") == ERROR_FILE_READ_ONLY);
    CHECK(volume_create_link(v, "new", "x") == ERROR_FILE_READ_ONLY);
    CHECK(volume_change(v, "changes/emptied", &date) == ERROR_FILE_READ_ONLY);
    CHECK(volume_change(v, "changes/emptied", &mark) == ERROR_FILE_READ_ONLY);
    CHECK(volume_remove(v, "changes/emptied") == ERROR_FILE_READ_ONLY);
    CHECK(volume_rename(v, "changes/emptied", "new") == ERROR_FILE_READ_ONLY);
    CHECK(volume_rename(v, "changes/emptied", "changes/emptied") == ERROR_FILE_READ_ONLY);
    CHECK(volume_rename(v, "names/moved/b", "names/moved/link") == ERROR_FILE_READ_ONLY);
    CHECK(w->image.writes == writes);
    w->image.sectors.read_only = false;
}

/* What is on the card itself, and not only in FatFs's memory: mounts it a second time. */
static bool is_on_card(const char *path, const uint8_t *expected, size_t size)
{
    static uint8_t data[40000];
    Written again;
    size_t got = 0;
    File *file;
    Error e;

    if (!mount_written(&again))
        return false;
    e = volume_open(again.volume, path, OPEN_READ, &file);
    if (e == OK) {
        e = file_read(file, 0, data, size, &got);
        CHECK(file_close(file) == OK);
    }
    CHECK(fat_unmount(again.volume) == OK);
    image_close(&again.image);
    return e == OK && got == size && memcmp(data, expected, size) == 0;
}

/* A write that fails in the middle, on a file already saved: what it says that it wrote is kept,
 * even if nothing else is written. */
static void test_unfinished_write(Written *w)
{
    static uint8_t data[30000];
    size_t written = 0;
    bool partly = false;
    Error e = ERROR_DISK_DAMAGED;

    for (size_t i = 0; i < sizeof data; i++)
        data[i] = volume_byte(i + 3);
    for (unsigned failing = 1; e != OK && failing < 1000; failing++) {
        File *file;

        CHECK(volume_open(w->volume, "unfinished", OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &file) ==
              OK);
        if (!file)
            return;
        CHECK(file_write(file, 0, data, 100, &written) == OK && file_flush(file) == OK);
        w->image.failing_write = w->image.writes + failing;
        e = file_write(file, 100, data + 100, sizeof data - 100, &written);
        w->image.failing_write = 0;
        CHECK(e == OK || e == ERROR_DISK_DAMAGED);
        partly |= e != OK && written > 0;
        CHECK(file_flush(file) == OK && is_on_card("unfinished", data, 100 + written));
        CHECK(file_close(file) == OK);
    }
    CHECK(e == OK && partly);
}

/* One write to the card fails, each time another one. The same call then works, and nothing of what
 * was written before is lost. */
static void test_write_errors(Written *w)
{
    static uint8_t data[30000], read[30000];
    Volume *v = w->volume;
    size_t written, got;
    unsigned failing;
    bool failed = true;

    for (size_t i = 0; i < sizeof data; i++)
        data[i] = volume_byte(i + 5);
    for (failing = 1; failed && failing < 1000; failing++) {
        File *file, *other;
        size_t at = 0;
        Error e;

        failed = false;
        CHECK(volume_open(v, "errors", OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &file) == OK);
        CHECK(volume_open(v, "errors too", OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &other) == OK);
        if (!file || !other)
            return;
        w->image.failing_write = w->image.writes + failing;
        while (at < sizeof data) {
            size_t size = at % 3 ? 5000 : 777;

            size = size < sizeof data - at ? size : sizeof data - at;
            e = file_write(file, at, data + at, size, &written);
            CHECK(e == OK ? written == size : e == ERROR_DISK_DAMAGED && !failed);
            failed |= e != OK;
            at += written;
            e = file_append(other, "x", 1, &written);
            CHECK(e == OK ? written == 1 : e == ERROR_DISK_DAMAGED && !failed);
            failed |= e != OK;
        }
        e = file_flush(file);
        CHECK(e == OK || (e == ERROR_DISK_DAMAGED && !failed));
        if (e != OK) {
            failed = true;
            CHECK(file_flush(file) == OK);
        }
        CHECK(is_on_card("errors", data, sizeof data));
        /* The copy of the table and the summary of FAT32 fail without an error. */
        failed |= w->image.writes >= w->image.failing_write;
        w->image.failing_write = 0;
        CHECK(file_read(file, 0, read, sizeof read, &got) == OK && got == sizeof read &&
              memcmp(read, data, got) == 0);
        CHECK(file_close(file) == OK && file_close(other) == OK);
        CHECK(volume_open(v, "errors", OPEN_READ, &file) == OK);
        CHECK(file_read(file, 0, read, sizeof read, &got) == OK && got == sizeof read &&
              memcmp(read, data, got) == 0);
        CHECK(file_close(file) == OK);
    }
    CHECK(!failed && failing > 10);
}

/* What fat_remove_left does with each thing, on a card mounted with the mark or without it. */
static void test_removing_left(const char *size, const char *make, const char *check, bool marked)
{
    static const FileChanges read_only = { .set_read_only = true, .read_only = true };
    static char data[50000];
    bool keeps = marked || strstr(make, "-F 12");
    Written w, copy;
    VolumeInfo before, after;
    size_t written;
    File *file;

    if (!make_written(&w, size, make, check))
        return;
    CHECK(volume_open(w.volume, "file", OPEN_WRITE | OPEN_NEW, &file) == OK);
    CHECK(file_append(file, data, sizeof data, &written) == OK && file_close(file) == OK);
    CHECK(volume_create_folder(w.volume, "folder") == OK);
    volume_put(w.volume, "empty", "");
    volume_put(w.volume, "kept", "1");
    CHECK(volume_change(w.volume, "kept", &read_only) == OK);
    if (marked) /* as a cut would leave it: the mark is still on */
        run("cp written.img left.img");
    CHECK(fat_finish(w.volume) == OK && fat_unmount(w.volume) == OK);
    image_close(&w.image);
    if (!marked)
        run("cp written.img left.img");

    image_open(&copy.image, "left.img");
    CHECK(fat_mount(&copy.image.sectors, &copy.volume) == OK);
    CHECK(fat_needs_repair(copy.volume) == (marked && !strstr(make, "-F 12")));
    CHECK(volume_info(copy.volume, &before) == OK);
    CHECK(fat_remove_left(copy.volume, "file") == OK);
    CHECK(volume_look(copy.volume, "file") == ERROR_FILE_NOT_FOUND);
    CHECK(volume_info(copy.volume, &after) == OK);
    CHECK(keeps ? after.free == before.free : after.free > before.free);
    CHECK(fat_remove_left(copy.volume, "folder") == OK);
    CHECK(volume_look(copy.volume, "folder") == (keeps ? OK : ERROR_FILE_NOT_FOUND));
    CHECK(fat_remove_left(copy.volume, "empty") == OK);
    CHECK(volume_look(copy.volume, "empty") == ERROR_FILE_NOT_FOUND);
    CHECK(fat_remove_left(copy.volume, "kept") == ERROR_FILE_READ_ONLY);
    CHECK(volume_has(copy.volume, "kept", "1"));
    CHECK(fat_remove_left(copy.volume, "nothing") == ERROR_FILE_NOT_FOUND);
    CHECK(fat_unmount(copy.volume) == OK);
    image_close(&copy.image);
    run("rm written.img left.img");
}

static void test_writing(const char *format, const char *size, const char *make, const char *check)
{
    bool is_exfat = strcmp(format, "exFAT") == 0;
    Written w;

    if (!make_written(&w, size, make, check))
        return;
    volume_test_opening(w.volume);
    volume_test_card_names(w.volume);
    if (!check_written(&w))
        return;
    volume_test_writing(w.volume);
    if (!check_written(&w))
        return;
    volume_test_names(w.volume);
    test_other_names(w.volume, is_exfat);
    if (!check_written(&w))
        return;
    volume_test_changes(w.volume);
    if (!check_written(&w))
        return;
    volume_test_changed(w.volume);
    test_read_only_card(&w);
    if (strcmp(format, "FAT12") == 0 || strcmp(format, "FAT16") == 0)
        test_full_main_folder(w.volume);
    volume_test_full(w.volume);
    if (!check_written(&w))
        return;
    test_unfinished_write(&w);
    test_write_errors(&w); /* last: a failed write may leave lost clusters */
    CHECK(fat_unmount(w.volume) == OK);
    image_close(&w.image);
    run("rm written.img");
}

/* A file with the most bytes that FAT can have, and one with more on exFAT. */
static void test_largest_file(bool is_exfat)
{
    const uint64_t most = UINT32_MAX;
    Written w = { .check = is_exfat ? "fsck.exfat -n" : "fsck.fat -n" };
    char data[20];
    size_t done;
    FileInfo info;
    File *file;
    FIL large;

    run("truncate -s 5G written.img && %s written.img",
        is_exfat ? "mkfs.exfat -c 128K" : "mkfs.fat -F 32 -s 64");
    if (!mount_written(&w))
        return;
    CHECK(volume_open(w.volume, "largest", OPEN_WRITE | OPEN_NEW, &file) == OK);
    if (!is_exfat) {
        CHECK(file_write(file, most, "x", 1, &done) == ERROR_FILE_TOO_BIG && done == 0);
        CHECK(file_write(file, most - 1, "xy", 2, &done) == ERROR_FILE_TOO_BIG && done == 0);
        CHECK(file_write(file, UINT64_MAX, "xy", 2, &done) == ERROR_FILE_TOO_BIG);
        CHECK(file_set_size(file, most + 1) == ERROR_FILE_TOO_BIG);
        CHECK(file_info(file, &info) == OK && info.size == 0);
    } else {
        CHECK(file_write(file, UINT64_MAX, "xy", 2, &done) == ERROR_FILE_TOO_BIG);
        CHECK(file_set_size(file, UINT64_MAX) == ERROR_FILE_NO_SPACE);
    }
    CHECK(file_close(file) == OK);
    /* By FatFs, which leaves what was on the card: writing 4 GB of zeros takes long. */
    CHECK(f_open(&large, "0:largest", FA_WRITE) == FR_OK);
    CHECK(f_lseek(&large, most - 1) == FR_OK && f_close(&large) == FR_OK);
    CHECK(volume_open(w.volume, "largest", OPEN_WRITE, &file) == OK);
    CHECK(file_append(file, "end", 3, &done) == (is_exfat ? OK : ERROR_FILE_TOO_BIG));
    CHECK(done == (is_exfat ? 3 : 0));
    if (!is_exfat)
        CHECK(file_append(file, "e", 1, &done) == OK && done == 1);
    CHECK(file_read(file, most - 3, data, sizeof data, &done) == OK &&
          done == (is_exfat ? 5 : 3) && memcmp(data, "\0\0end", done) == 0);
    CHECK(file_close(file) == OK);
    CHECK(volume_file_info(w.volume, "largest", &info) == OK &&
          info.size == (is_exfat ? most + 2 : most));
    if (!is_exfat) { /* fsck.fat 4.2 counts the bytes of its clusters in 32 bits, and gets 0 */
        CHECK(volume_open(w.volume, "largest", OPEN_WRITE, &file) == OK);
        CHECK(file_set_size(file, most - 32768) == OK && file_close(file) == OK);
    }
    end_written(&w);
    run("rm written.img");
}

static void test_dates(void)
{
    const int64_t day = INT64_C(86400) * 1000000;
    const int64_t first = from_fat_date(0), last = to_fat_date(INT64_MAX);

    CHECK(first == INT64_C(315532800) * 1000000);
    CHECK(from_fat_date((uint32_t)last) == INT64_C(4354819198) * 1000000); /* 2107-12-31 23:59:58 */
    CHECK(from_fat_date(to_fat_date(INT64_MIN)) == first && from_fat_date(to_fat_date(0)) == first);
    for (int64_t d = 0; d < 128 * 365 + 31; d++) { /* each day of 1980 to 2107 */
        int64_t time = first + d * day + d % 43200 * 2000000;

        CHECK(from_fat_date(to_fat_date(time)) == time);
        CHECK(from_fat_date(to_fat_date(time + 1999999)) == time);
        CHECK(d == 0 || to_fat_date(time) > to_fat_date(time - day));
    }
}

void kernel_main(void)
{
    images_begin();
    test_dates();
    test_writing("FAT12", "8M", "mkfs.fat -F 12 -s 8", "fsck.fat -n");
    test_writing("FAT16", "20M", "mkfs.fat -F 16", "fsck.fat -n");
    test_writing("FAT32", "40M", "mkfs.fat -F 32 -s 1", "fsck.fat -n");
    test_writing("exFAT", "20M", "mkfs.exfat", "fsck.exfat -n");
    test_writing("exFAT", "5M", "mkfs.exfat -c 512", "fsck.exfat -n");
    for (int marked = 0; marked < 2; marked++) {
        test_removing_left("8M", "mkfs.fat -F 12 -s 8", "fsck.fat -n", marked);
        test_removing_left("20M", "mkfs.fat -F 16", "fsck.fat -n", marked);
        test_removing_left("40M", "mkfs.fat -F 32 -s 1", "fsck.fat -n", marked);
        test_removing_left("20M", "mkfs.exfat", "fsck.exfat -n", marked);
    }
    test_largest_file(false);
    test_largest_file(true);
    images_end();
    test_end();
}
