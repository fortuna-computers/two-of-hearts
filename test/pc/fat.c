/* The FAT code reading, on images of each format made by the PC's tools. The files are put in with
 * FatFs itself, and fsck says whether the image is right. */
#include "fs/fat.h"

#include "../kernel/volume.h"
#include "ff.h"
#include "image.h"

/* Hidden files that aren't links. */
typedef struct {
    const char *path;
    size_t size;
    const char *text; /* NULL: all "a" */
} Hidden;
static const Hidden hidden[] = {
    { "zeros", 5, "a\0b\0c" },     { "lines", 9, "one\ntwo.." }, { "line end", 4, "one\n" },
    { "long", 1024, NULL },        { "nothing", 0, "" },
};
#define HIDDEN (sizeof hidden / sizeof hidden[0])
#define LONGEST_LINK "longest link" /* 1,023 bytes */
#define MORE (HIDDEN + 2)           /* that one, and "dated" */

/* The first volume mounted is FatFs's drive 0. */
static const char *fat_path(const char *path)
{
    static char text[2000];

    snprintf(text, sizeof text, "0:%s", path);
    return text;
}

static void create_file(const char *path, const void *data, size_t size, BYTE marks)
{
    FIL file;
    UINT written = 0;

    CHECK(f_open(&file, fat_path(path), FA_WRITE | FA_CREATE_NEW) == FR_OK);
    CHECK(f_write(&file, data, (UINT)size, &written) == FR_OK && written == size);
    CHECK(f_close(&file) == FR_OK);
    if (marks)
        CHECK(f_chmod(fat_path(path), marks, marks) == FR_OK);
}

static void put_content(void)
{
    static uint8_t data[100000];
    char path[40], text[1024];
    FILINFO dated = { .fdate = (2024 - 1980) << 9 | 2 << 5 | 29,
                      .ftime = 13 << 11 | 45 << 5 | 58 / 2 };

    for (size_t i = 0; i < sizeof data; i++)
        data[i] = volume_byte(i);
    for (size_t i = 0; i < VOLUME_CONTENTS; i++) {
        const VolumeContent *c = &volume_content[i];

        if (c->type == FILE_FOLDER)
            CHECK(f_mkdir(fat_path(c->path)) == FR_OK);
        else if (c->type == FILE_LINK)
            create_file(c->path, c->target, strlen(c->target), AM_HID);
        else
            create_file(c->path, data, c->size,
                        (c->executable ? AM_SYS : 0) | (c->read_only ? AM_RDO : 0));
    }
    for (unsigned n = 0; n < MANY; n++) {
        snprintf(path, sizeof path, "many/file%u.txt", n);
        snprintf(text, sizeof text, "%u", n);
        create_file(path, text, strlen(text), 0);
    }
    memset(text, 'a', sizeof text);
    for (size_t i = 0; i < HIDDEN; i++)
        create_file(hidden[i].path, hidden[i].text ? hidden[i].text : text, hidden[i].size, AM_HID);
    create_file(LONGEST_LINK, text, 1023, AM_HID);
    create_file("dated", "", 0, 0);
    CHECK(f_utime(fat_path("dated"), &dated) == FR_OK);
}

static bool same_file(Volume *v, const char *a, const char *b)
{
    FileInfo one, two;

    return volume_file_info(v, a, &one) == OK && volume_file_info(v, b, &two) == OK &&
           one.id == two.id && one.size == two.size;
}

static void test_fat_only(Volume *v, const char *format)
{
    FileInfo info, other;
    VolumeInfo volume;
    File *file;
    char target[1024];

    for (size_t i = 0; i < HIDDEN; i++) {
        CHECK(volume_file_info(v, hidden[i].path, &info) == OK && info.type == FILE_ORDINARY &&
              info.size == hidden[i].size);
        CHECK(volume_try_open(v, hidden[i].path, OPEN_READ) == OK);
    }
    CHECK(volume_file_info(v, LONGEST_LINK, &info) == OK && info.type == FILE_LINK);
    CHECK(volume_read_link(v, LONGEST_LINK, target, sizeof target) == OK &&
          strlen(target) == 1023);

    CHECK(same_file(v, "large.bin", "LARGE.Bin"));
    CHECK(same_file(v, "Ação é ñ.txt", "aÇÃO É Ñ.TXT"));
    CHECK(same_file(v, "folder/deeper", "FOLDER/Deeper"));
    CHECK(same_file(v, "empty.txt", "EMPTY.TXT"));
    CHECK(volume_open(v, "Folder/INSIDE.txt", OPEN_READ, &file) == OK);
    CHECK(file_info(file, &info) == OK && volume_file_info(v, "folder/inside.txt", &other) == OK &&
          info.id == other.id);
    CHECK(file_close(file) == OK);
    if (strcmp(format, "exFAT") != 0)
        CHECK(same_file(v, "sector and one.bin", "SECTOR~1.BIN"));

    CHECK(volume_file_info(v, "dated", &info) == OK &&
          info.changed == INT64_C(1709214358) * 1000000); /* 2024-02-29 13:45:58 */
    CHECK(volume_file_info(v, "one", &info) == OK &&
          info.changed == INT64_C(1767225600) * 1000000); /* 2026-01-01 */
    CHECK(volume_file_info(v, "", &info) == OK &&
          info.changed == INT64_C(315532800) * 1000000); /* 1980-01-01 */

    CHECK(volume_info(v, &volume) == OK && strcmp(volume.format, format) == 0);
    CHECK(volume.free > 0 && volume.free < volume.size && !volume.read_only);
}

/* Every byte of it is read again after an error, so nothing old was kept. */
static void test_read_errors(Volume *v, Image *image)
{
    uint8_t *data = malloc(100000);
    unsigned failed = 0;
    File *file;
    size_t got;
    uint64_t sector, end = image->sectors.count;

    CHECK(volume_open(v, "large.bin", OPEN_READ, &file) == OK);
    /* Where the middle of the file is: the sector with these bytes. */
    for (sector = 0; sector < end; sector++) {
        CHECK(image_read(&image->sectors, sector, 1, data) == OK);
        if (volume_bytes_are_right(data, 60 * 512, 512))
            break;
    }
    CHECK(sector < end);
    image->bad = sector;
    CHECK(file_read(file, 0, data, 100000, &got) == ERROR_DISK_DAMAGED);
    CHECK(got <= 60 * 512 && volume_bytes_are_right(data, 0, got));
    /* The sector before it is in FatFs's buffer, which the failed read spoils. */
    CHECK(file_read(file, 59 * 512 + 100, data, 10, &got) == OK && got == 10);
    CHECK(file_read(file, 60 * 512 + 100, data, 10, &got) == ERROR_DISK_DAMAGED && got == 0);
    CHECK(file_read(file, 59 * 512 + 100, data, 10, &got) == OK && got == 10 &&
          volume_bytes_are_right(data, 59 * 512 + 100, 10));
    image->bad = 0;
    CHECK(file_read(file, 60 * 512 + 100, data, 10, &got) == OK && got == 10 &&
          volume_bytes_are_right(data, 60 * 512 + 100, 10));
    CHECK(file_read(file, 0, data, 100000, &got) == OK && got == 100000 &&
          volume_bytes_are_right(data, 0, got));
    CHECK(file_close(file) == OK);

    /* Any sector that a list needs: an error, never a list that ends early. */
    for (uint64_t bad = 0; bad < end && failed < 3; bad++) {
        static char name[FILE_NAME_SIZE];
        FileInfo info;
        Folder *many;
        unsigned count = 0;
        Error e;

        image->bad = 0;
        CHECK(image_read(&image->sectors, bad, 1, data) == OK);
        if (!memmem(data, 512, "\x2e\0t\0x\0t\0", 8) && !memmem(data, 512, "FILE", 4))
            continue;
        image->bad = bad;
        if (volume_open_folder(v, "many", &many) == OK) {
            while ((e = folder_next(many, name, &info)) == OK && name[0])
                count++;
            CHECK(e == OK ? count == MANY : e == ERROR_DISK_DAMAGED);
            if (e != OK) {
                CHECK(folder_next(many, name, &info) == e);
                failed++;
            }
            folder_close(many);
        }
    }
    CHECK(failed == 3);
    image->bad = 0;
    free(data);
}

/* all: not only what shows that the right part of the card was found. */
static void test_mounted(const char *name, const char *format, bool all)
{
    Image image;
    Volume *v;
    File *file;

    image_open(&image, name);
    CHECK(fat_mount(&image.sectors, &v) == OK);
    if (!v)
        return;
    test_fat_only(v, format);
    if (all) {
        volume_test_reading(v, MORE);
        volume_test_card_paths(v);
        test_read_errors(v, &image);
    } else {
        volume_test_list(v, "", MORE);
        volume_test_many(v);
    }
    CHECK(volume_open(v, "one", OPEN_READ, &file) == OK && fat_unmount(v) == ERROR_FILE_OPEN);
    CHECK(file_close(file) == OK && fat_unmount(v) == OK);
    CHECK(image.writes == 0);
    image_close(&image);
}

static void test_format(const char *format, const char *size, const char *make, const char *check)
{
    Image image;
    Volume *v;

    run("truncate -s %s files.img && %s files.img", size, make);
    image_open(&image, "files.img");
    CHECK(fat_mount(&image.sectors, &v) == OK);
    if (!v)
        return;
    put_content();
    CHECK(fat_finish(v) == OK && fat_unmount(v) == OK);
    image_close(&image);
    run("%s files.img", check);
    test_mounted("files.img", format, true);

    run("truncate -s 200M disk.img; printf 'label: dos\\n2048,2048,83\\n8192,,7\\n' | "
        "sfdisk disk.img; dd if=files.img of=disk.img bs=1M seek=4 conv=notrunc,sparse");
    test_mounted("disk.img", format, false);
    run("rm disk.img; truncate -s 200M disk.img; printf 'label: gpt\\n2048,2048\\n8192,\\n' | "
        "sfdisk disk.img; dd if=files.img of=disk.img bs=1M seek=4 conv=notrunc,sparse");
    test_mounted("disk.img", format, false);
    run("rm disk.img files.img");
}

static void test_mounting(void)
{
    Image images[5];
    Volume *volumes[5];
    VolumeInfo info;

    run("truncate -s 1M small.img; mkfs.fat small.img");
    for (int i = 0; i < 5; i++) {
        image_open(&images[i], "small.img");
        CHECK(fat_mount(&images[i].sectors, &volumes[i]) == (i < 4 ? OK : ERROR_BAD_REQUEST));
    }
    CHECK(!volumes[4] && fat_unmount(volumes[1]) == OK);
    images[4].sectors.read_only = true;
    CHECK(fat_mount(&images[4].sectors, &volumes[1]) == OK);
    CHECK(volume_info(volumes[1], &info) == OK && info.read_only);
    for (int i = 0; i < 4; i++)
        CHECK(fat_unmount(volumes[i]) == OK);

    /* The table of FAT is said to be larger than the card (CVE-2026-6682). */
    run("cp small.img bad.img; printf '\\377\\377' | dd of=bad.img bs=1 seek=22 conv=notrunc");
    image_close(&images[0]);
    image_open(&images[0], "bad.img");
    CHECK(fat_mount(&images[0].sectors, &volumes[0]) == ERROR_FILE_DAMAGED && !volumes[0]);
    CHECK(pwrite(images[0].fd, "\0", 1, 510) == 1);
    CHECK(fat_mount(&images[0].sectors, &volumes[0]) == ERROR_NOT_SUPPORTED && !volumes[0]);
    for (int i = 0; i < 5; i++)
        image_close(&images[i]);
}

void kernel_main(void)
{
    images_begin();
    test_mounting();
    test_format("FAT12", "8M", "mkfs.fat -F 12 -s 8", "fsck.fat -n");
    test_format("FAT16", "20M", "mkfs.fat -F 16", "fsck.fat -n");
    test_format("FAT32", "40M", "mkfs.fat -F 32 -s 1", "fsck.fat -n");
    test_format("exFAT", "20M", "mkfs.exfat", "fsck.exfat -n");
    images_end();
    test_end();
}
