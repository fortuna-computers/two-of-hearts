/* Formatting cards, on images. The PC's fsck and the kernel's own FAT code say whether what it
 * wrote is right. */
#include "format-card.h"

#include "../kernel/file-tests.h"
#include "fs/fat.h"
#include "fs/partition.h"
#include "image.h"

#define FIRST 63 /* where the partition starts */
#define GPT_COPY 33
#define SECTORS_32_GB UINT64_C(67108864)

static uint8_t work[32768];

static Error format(Image *image, CardFormat how)
{
    return format_card(&image->sectors, how, 1234, work, sizeof work);
}

static void make_image(Image *image, const char *name, uint64_t sectors)
{
    run("rm -f %s; truncate -s %llu %s", name, (unsigned long long)sectors * SECTOR_SIZE, name);
    image_open(image, name);
    CHECK(image->sectors.count == sectors);
}

static uint32_t number_at(const uint8_t *at, unsigned bytes)
{
    uint32_t number = 0;

    while (bytes--)
        number = number << 8 | at[bytes];
    return number;
}

static void read_sector(Image *image, uint64_t sector, uint8_t to[SECTOR_SIZE])
{
    memset(to, 0, SECTOR_SIZE);
    CHECK(image->sectors.read(&image->sectors, sector, 1, to) == OK);
}

static bool are_zeros(Image *image, uint64_t first, uint64_t count)
{
    static const uint8_t zeros[SECTOR_SIZE];
    uint8_t sector[SECTOR_SIZE];

    for (; count; first++, count--) {
        read_sector(image, first, sector);
        if (memcmp(sector, zeros, sizeof sector) != 0)
            return false;
    }
    return true;
}

/* The partition copied out, only where the image has data: dd would read all of the 64 GB. */
static void check_with_fsck(Image *image, bool is_exfat)
{
    static uint8_t data[1 << 16];
    const off_t start = FIRST * SECTOR_SIZE;
    off_t at = start, end;
    char path[100];
    int to;

    snprintf(path, sizeof path, "%s/partition.img", folder);
    to = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600);
    CHECK(to >= 0 && ftruncate(to, (off_t)image->sectors.count * SECTOR_SIZE - start) == 0);
    while ((at = lseek(image->fd, at, SEEK_DATA)) >= 0) {
        end = lseek(image->fd, at, SEEK_HOLE);
        while (at < end) {
            size_t size = end - at < (off_t)sizeof data ? (size_t)(end - at) : sizeof data;

            if (pread(image->fd, data, size, at) != (ssize_t)size ||
                pwrite(to, data, size, at - start) != (ssize_t)size) {
                CHECK(!"copied");
                close(to);
                return;
            }
            at += (off_t)size;
        }
    }
    close(to);
    run("%s -n partition.img", is_exfat ? "fsck.exfat" : "fsck.fat");
    run("rm partition.img");
}

static bool has_one_partition(Image *image, bool is_exfat)
{
    uint8_t sector[SECTOR_SIZE];
    Partition found;

    read_sector(image, 0, sector);
    return partition_find(&image->sectors, &found) == OK && found.others == 0 &&
           found.first == FIRST && found.count == image->sectors.count - FIRST &&
           sector[446 + 4] == (is_exfat ? 0x07 : 0x0c);
}

static uint32_t serial_number(Image *image, bool is_exfat)
{
    uint8_t sector[SECTOR_SIZE];

    read_sector(image, FIRST, sector);
    return number_at(sector + (is_exfat ? 100 : 67), 4);
}

static void check_layout(Image *image, bool is_exfat)
{
    uint8_t sector[SECTOR_SIZE];

    CHECK(has_one_partition(image, is_exfat));
    read_sector(image, FIRST, sector);
    if (is_exfat) {
        CHECK(memcmp(sector + 3, "EXFAT   ", 8) == 0);
        CHECK((FIRST + number_at(sector + 88, 4)) % 32768 == 0);
    } else {
        CHECK(memcmp(sector + 82, "FAT32   ", 8) == 0 && sector[16] == 2);
        CHECK((FIRST + number_at(sector + 14, 2) + 2 * number_at(sector + 36, 4)) % 8192 == 0);
    }
}

static void test_format(CardFormat how, bool is_exfat, uint64_t sectors)
{
    char name[NAME_SIZE];
    FileTree *tree = NULL;
    FileInfo info;
    Folder *root;
    Image image;

    make_image(&image, "card.img", sectors);
    CHECK(format(&image, how) == OK);
    check_layout(&image, is_exfat);
    check_with_fsck(&image, is_exfat);
    CHECK(fat_mount(&image.sectors, &tree) == OK);
    if (!tree)
        return;
    CHECK(tree_open_folder(tree, "", &root) == OK);
    CHECK(folder_next(root, name, &info) == OK && !name[0]);
    folder_close(root);
    tree_put(tree, "A file.txt", "its text");
    CHECK(tree_has(tree, "A file.txt", "its text"));
    CHECK(fat_finish(tree) == OK && fat_unmount(tree) == OK);
    check_with_fsck(&image, is_exfat);
    image_close(&image);
    run("rm card.img");
}

/* The kernel's copy of FatFs goes on with its card while this one formats another. */
static void test_other_card_mounted(void)
{
    static uint8_t data[100000];
    Image mounted, other;
    FileTree *tree = NULL;
    File *file = NULL;
    size_t written;

    for (size_t i = 0; i < sizeof data; i++)
        data[i] = tree_byte(i);
    make_image(&mounted, "mounted.img", 131072);
    make_image(&other, "other.img", 131072);
    CHECK(format(&mounted, FORMAT_FAT32) == OK && fat_mount(&mounted.sectors, &tree) == OK);
    if (!tree)
        return;
    CHECK(tree_open(tree, "file", OPEN_WRITE | OPEN_NEW, &file) == OK);
    if (!file)
        return;
    CHECK(file_write(file, 0, data, 50001, &written) == OK && written == 50001);
    CHECK(format(&other, FORMAT_EXFAT) == OK);
    CHECK(file_write(file, 50001, data + 50001, sizeof data - 50001, &written) == OK &&
          written == sizeof data - 50001);
    CHECK(tree_has_bytes(file, 0, sizeof data));
    CHECK(file_close(file) == OK && fat_finish(tree) == OK && fat_unmount(tree) == OK);
    check_with_fsck(&mounted, false);
    check_with_fsck(&other, true);
    image_close(&mounted);
    image_close(&other);
    run("rm mounted.img other.img");
}

static void test_serial_number(CardFormat how)
{
    bool is_exfat = how == FORMAT_EXFAT;
    uint32_t first;
    Image image;

    make_image(&image, "card.img", 131072);
    CHECK(format_card(&image.sectors, how, 1, work, sizeof work) == OK);
    first = serial_number(&image, is_exfat);
    CHECK(format_card(&image.sectors, how, 2, work, sizeof work) == OK);
    CHECK(serial_number(&image, is_exfat) != first);
    CHECK(format_card(&image.sectors, how, 1, work, sizeof work) == OK);
    CHECK(serial_number(&image, is_exfat) == first);
    image_close(&image);
}

static void test_refused(void)
{
    Image image;

    make_image(&image, "card.img", 40960); /* 20 MB */
    CHECK(format(&image, FORMAT_FAT32) == ERROR_NOT_SUPPORTED);
    CHECK(format(&image, FORMAT_EXFAT) == ERROR_NOT_SUPPORTED);
    CHECK(format(&image, FORMAT_BY_SIZE) == ERROR_NOT_SUPPORTED);
    image.sectors.count = 0;
    CHECK(format(&image, FORMAT_BY_SIZE) == ERROR_NOT_SUPPORTED);
    image.sectors.count = UINT64_C(1) << 32;
    CHECK(format(&image, FORMAT_FAT32) == ERROR_NOT_SUPPORTED);
    CHECK(format(&image, FORMAT_EXFAT) == ERROR_NOT_SUPPORTED);
    image.sectors.count = 131072; /* large enough: what is wrong is something else */
    CHECK(format_card(&image.sectors, FORMAT_FAT32, 1, work, 511) == ERROR_BAD_REQUEST);
    CHECK(format_card(&image.sectors, FORMAT_FAT32, 1, NULL, 512) == ERROR_BAD_REQUEST);
    image.sectors.read_only = true;
    CHECK(format(&image, FORMAT_FAT32) == ERROR_FILE_READ_ONLY);
    CHECK(format(&image, FORMAT_EXFAT) == ERROR_FILE_READ_ONLY);
    CHECK(image.writes == 0);
    image_close(&image);
}

/* f_mkfs leaves in the last sector of exFAT's table of capital letters, after its end, what was in
 * work: nobody reads it. */
static void clear_after_capitals(Image *image)
{
    static const uint8_t zeros[SECTOR_SIZE];
    uint8_t sector[SECTOR_SIZE];
    uint64_t files, cluster, end;

    read_sector(image, FIRST, sector);
    files = FIRST + number_at(sector + 88, 4);
    cluster = UINT64_C(1) << sector[109];
    read_sector(image, files + (number_at(sector + 96, 4) - 2) * cluster, sector); /* main folder */
    CHECK(sector[64] == 0x82);
    end = (files + (number_at(sector + 64 + 20, 4) - 2) * cluster) * SECTOR_SIZE +
          number_at(sector + 64 + 24, 4);
    size_t left = (size_t)(-end % SECTOR_SIZE);
    CHECK(pwrite(image->fd, zeros, left, (off_t)end) == (ssize_t)left);
}

static void test_work_size(CardFormat how)
{
    Image small, large;

    make_image(&small, "small.img", 131072);
    make_image(&large, "large.img", 131072);
    CHECK(format_card(&small.sectors, how, 1, work, 512) == OK);
    CHECK(format_card(&large.sectors, how, 1, work, sizeof work) == OK);
    CHECK(small.writes > large.writes);
    if (how == FORMAT_EXFAT) {
        clear_after_capitals(&small);
        clear_after_capitals(&large);
    }
    run("cmp small.img large.img");
    image_close(&small);
    image_close(&large);
    run("rm small.img large.img");
}

/* make: puts something in card.img, of 64 MB. */
static void test_what_was_there(const char *make, CardFormat how)
{
    bool is_exfat = how == FORMAT_EXFAT;
    Image image;

    run("rm -f card.img; truncate -s 64M card.img; %s", make);
    image_open(&image, "card.img");
    CHECK(!are_zeros(&image, 0, FIRST));
    CHECK(format(&image, how) == OK);
    check_layout(&image, is_exfat);
    CHECK(are_zeros(&image, 1, FIRST - 1));
    CHECK(are_zeros(&image, image.sectors.count - GPT_COPY, GPT_COPY));
    check_with_fsck(&image, is_exfat);
    image_close(&image);
}

/* ---- The order of the writes ---- */

/* An image that remembers what it was asked. The first member of image is its Sectors. */
typedef struct {
    Image image;
    unsigned flushes, failing_flush; /* as writes and failing_write */
    unsigned count;
    struct {
        bool is_flush;
        uint64_t sector;
        Error found;     /* by partition_find, right after it */
        uint64_t first;
    } events[500];
} Recorder;

static void record(Recorder *r, bool is_flush, uint64_t sector)
{
    Partition found;

    CHECK(r->count < sizeof r->events / sizeof r->events[0]);
    if (r->count == sizeof r->events / sizeof r->events[0])
        return;
    r->events[r->count].is_flush = is_flush;
    r->events[r->count].sector = sector;
    r->events[r->count].found = partition_find(&r->image.sectors, &found);
    r->events[r->count++].first = found.first;
}

static Error record_write(Sectors *s, uint64_t sector, uint32_t count, const void *from)
{
    Error e = image_write(s, sector, count, from);

    record((Recorder *)s, false, sector);
    return e;
}

static Error record_flush(Sectors *s)
{
    Recorder *r = (Recorder *)s;

    record(r, true, 0);
    return ++r->flushes == r->failing_flush ? ERROR_NO_ANSWER : OK;
}

/* A card with FAT32 and no partition table, as it was before the first format. */
static void begin_recording(Recorder *r)
{
    static uint8_t start[(FIRST + 1) * SECTOR_SIZE];
    static bool saved;
    Partition found;

    memset(r, 0, sizeof *r);
    if (!saved)
        run("rm -f card.img; truncate -s 64M card.img; mkfs.fat -F 32 card.img");
    image_open(&r->image, "card.img");
    if (!saved)
        CHECK(pread(r->image.fd, start, sizeof start, 0) == sizeof start);
    saved = true;
    CHECK(pwrite(r->image.fd, start, sizeof start, 0) == sizeof start);
    CHECK(partition_find(&r->image.sectors, &found) == OK && found.first == 0);
    r->image.sectors.write = record_write;
    r->image.sectors.flush = record_flush;
}

/* Cut after any write, the card has no format; the new one appears with the last. */
static void test_order(CardFormat how, unsigned *writes, unsigned *flushes)
{
    static Recorder r;
    unsigned last;

    begin_recording(&r);
    CHECK(format(&r.image, how) == OK);
    image_close(&r.image);
    *writes = r.image.writes;
    *flushes = r.flushes;
    CHECK(r.count > 10 && r.flushes == 3);
    if (r.count <= 10)
        return;
    last = r.count - 1;
    CHECK(!r.events[0].is_flush && r.events[0].sector == 0 && r.events[1].is_flush);
    CHECK(r.events[last - 2].is_flush && r.events[last].is_flush);
    CHECK(!r.events[last - 1].is_flush && r.events[last - 1].sector == 0);
    for (unsigned i = 0; i < last - 1; i++) {
        CHECK(r.events[i].found == ERROR_NOT_SUPPORTED);
        CHECK(i == 0 || r.events[i].is_flush || r.events[i].sector != 0);
    }
    CHECK(r.events[last - 1].found == OK && r.events[last - 1].first == FIRST);
}

static void test_errors(CardFormat how, unsigned writes, unsigned flushes)
{
    static Recorder r;
    Partition found;

    for (unsigned failing = 1; failing <= writes; failing++) {
        begin_recording(&r);
        r.image.failing_write = failing;
        CHECK(format(&r.image, how) == ERROR_DISK_DAMAGED);
        CHECK(r.image.writes == failing && !r.events[r.count - 1].is_flush);
        CHECK(partition_find(&r.image.sectors, &found) ==
              (failing == 1 ? OK : ERROR_NOT_SUPPORTED));
        image_close(&r.image);
    }
    for (unsigned failing = 1; failing <= flushes; failing++) {
        begin_recording(&r);
        r.failing_flush = failing;
        CHECK(format(&r.image, how) == ERROR_NO_ANSWER);
        CHECK(r.flushes == failing && r.events[r.count - 1].is_flush);
        CHECK(partition_find(&r.image.sectors, &found) ==
              (failing == flushes ? OK : ERROR_NOT_SUPPORTED));
        image_close(&r.image);
    }
}

void kernel_main(void)
{
    unsigned writes, flushes;

    images_begin();
    test_format(FORMAT_FAT32, false, 131072); /* 64 MB */
    test_format(FORMAT_EXFAT, true, 131072);
    test_format(FORMAT_BY_SIZE, false, 131072);
    test_format(FORMAT_BY_SIZE, false, SECTORS_32_GB);
    test_format(FORMAT_BY_SIZE, true, SECTORS_32_GB + 1);
    test_format(FORMAT_EXFAT, true, 2 * SECTORS_32_GB);
    test_other_card_mounted();
    test_serial_number(FORMAT_FAT32);
    test_serial_number(FORMAT_EXFAT);
    test_refused();
    test_work_size(FORMAT_FAT32);
    test_work_size(FORMAT_EXFAT);
    test_what_was_there("printf 'label: gpt\\n2048,40960\\n43008,40960\\n' | sfdisk card.img",
                        FORMAT_FAT32);
    test_what_was_there("printf 'label: gpt\\n2048,40960\\n43008,40960\\n' | sfdisk card.img",
                        FORMAT_EXFAT);
    test_what_was_there("mkfs.fat -F 32 card.img", FORMAT_FAT32);
    test_what_was_there("mkfs.fat -F 32 card.img", FORMAT_EXFAT);
    test_order(FORMAT_FAT32, &writes, &flushes);
    test_errors(FORMAT_FAT32, writes, flushes);
    test_order(FORMAT_EXFAT, &writes, &flushes);
    test_errors(FORMAT_EXFAT, writes, flushes);
    images_end();
    test_end();
}
