/* Finding the partition with files, on tables made by sfdisk and on damaged ones. */
#include "fs/partition.h"

#include "image.h"

static Partition found;

/* fat.img and exfat.img: 1 MB of FAT, 2 MB of exFAT. disk.img: 64 MB, with this table. */
static void make_disk(const char *table)
{
    run("rm -f disk.img; truncate -s 64M disk.img; printf '%s' | sfdisk disk.img", table);
}

static void put(const char *file, unsigned sector)
{
    run("dd if=%s of=disk.img seek=%u conv=notrunc", file, sector);
}

static Error look(const char *name)
{
    Image image;
    Error e;

    image_open(&image, name);
    e = partition_find(&image.sectors, &found);
    CHECK((e == OK) == !found.problem[0] && image.writes == 0);
    image_close(&image);
    return e;
}

static bool is_at(uint64_t first, uint64_t count, unsigned others)
{
    return found.first == first && found.count == count && found.others == others;
}

static bool has_problem(const char *problem)
{
    if (strcmp(found.problem, problem) == 0)
        return true;
    test_print(found.problem);
    test_print("\n");
    return false;
}

static void change_bytes(off_t position, const void *bytes, size_t size)
{
    Image image;

    image_open(&image, "disk.img");
    CHECK(pwrite(image.fd, bytes, size, position) == (ssize_t)size);
    image_close(&image);
}

/* Changes bytes of disk.img to those of this text, without its final zero. */
#define change(position, text) change_bytes(position, text, sizeof text - 1)

static void test_no_table(void)
{
    CHECK(look("fat.img") == OK && is_at(0, 2048, 0));
    CHECK(look("exfat.img") == OK && is_at(0, 4096, 0));
    run("truncate -s 1M empty.img; head -c 1M /dev/urandom > random.img");
    run("printf '\\0\\0' | dd of=random.img bs=1 seek=510 conv=notrunc");
    run("truncate -s 8M ext4.img; mkfs.ext4 -q ext4.img; truncate -s 0 nothing.img");
    CHECK(look("empty.img") == ERROR_NOT_SUPPORTED &&
          has_problem("no FAT, exFAT or partition table"));
    CHECK(look("random.img") == ERROR_NOT_SUPPORTED &&
          has_problem("no FAT, exFAT or partition table"));
    CHECK(look("ext4.img") == ERROR_NOT_SUPPORTED &&
          has_problem("no FAT, exFAT or partition table"));
    CHECK(look("nothing.img") == ERROR_NOT_SUPPORTED);
}

static void test_mbr(void)
{
    make_disk("label: dos\n2048,2048,c\n4096,4096,7\n");
    CHECK(look("disk.img") == ERROR_NOT_SUPPORTED && found.others == 2 &&
          has_problem("none of its 2 partitions has FAT or exFAT"));
    put("exfat.img", 4096);
    CHECK(look("disk.img") == OK && is_at(4096, 4096, 1));
    put("fat.img", 2048);
    CHECK(look("disk.img") == OK && is_at(2048, 2048, 1));

    /* The type doesn't matter, only what is there. */
    make_disk("label: dos\n2048,2048,83\n");
    put("fat.img", 2048);
    CHECK(look("disk.img") == OK && is_at(2048, 2048, 0));

    /* Past the end of the card: its first sector (at 446 + 8), then its size. */
    change(454, "\xff\xff\xff\xff");
    CHECK(look("disk.img") == ERROR_NOT_SUPPORTED && has_problem("partition 1 isn't inside the card"));
    change(454, "\x00\x08\x00\x00\xff\xff\xff\xff");
    CHECK(look("disk.img") == ERROR_NOT_SUPPORTED && has_problem("partition 1 isn't inside the card"));
}

static void test_logical(void)
{
    make_disk("label: dos\n2048,2048,83\n4096,60000,5\n6144,2048,83\n10240,4096,7\n16384,2048,c\n");
    CHECK(look("disk.img") == ERROR_NOT_SUPPORTED && found.others == 4);
    put("fat.img", 16384);
    CHECK(look("disk.img") == OK && is_at(16384, 2048, 3));
    put("exfat.img", 10240);
    CHECK(look("disk.img") == OK && is_at(10240, 4096, 3));

    /* The chain starts at 4096. Now it ends there. */
    change(4096 * 512 + 446 + 16 + 4, "\x05\0\0\0\0\0\0\0");
    CHECK(look("disk.img") == ERROR_NOT_SUPPORTED && found.others == 2);

    /* A circle: the last sector of the chain becomes a copy of the one that points to it. */
    make_disk("label: dos\n4096,60000,5\n6144,2048,83\n10240,4096,7\n16384,2048,c\n");
    run("dd if=disk.img of=sector bs=512 skip=8192 count=1; "
        "dd if=sector of=disk.img bs=512 seek=14336 conv=notrunc");
    CHECK(look("disk.img") == ERROR_NOT_SUPPORTED && found.others == 3);

    /* Past the end. */
    change(4096 * 512 + 446 + 16 + 4, "\x05\0\0\0\xff\xff\xff\xff");
    CHECK(look("disk.img") == ERROR_NOT_SUPPORTED &&
          has_problem("the partition table points past the end of the card"));
}

static void test_gpt(void)
{
    make_disk("label: gpt\n2048,2048,L\n4096,4096\n8192,2048\n");
    CHECK(look("disk.img") == ERROR_NOT_SUPPORTED &&
          has_problem("none of its 3 partitions has FAT or exFAT"));
    put("exfat.img", 4096);
    CHECK(look("disk.img") == OK && is_at(4096, 4096, 2));

    /* The first entry, in sector 2: its last sector before its first, then past the end. */
    change(1024 + 40, "\0\0\0\0\0\0\0\0");
    CHECK(look("disk.img") == OK && is_at(4096, 4096, 2));
    change(1024 + 128 + 40, "\xff\xff\xff\xff\xff\xff\xff\xff");
    CHECK(look("disk.img") == ERROR_NOT_SUPPORTED);

    /* A million entries of 128 bytes: only 128 are read. */
    change(512 + 80, "\0\0\x10\0");
    CHECK(look("disk.img") == ERROR_NOT_SUPPORTED);
    change(512 + 84, "\0\0\0\0");
    CHECK(look("disk.img") == ERROR_NOT_SUPPORTED &&
          has_problem("the GPT partition table is damaged"));
    change(512 + 84, "\x80\0\0\0");
    change(512 + 72, "\xff\xff\xff\xff\xff\xff\xff\xff");
    CHECK(look("disk.img") == ERROR_NOT_SUPPORTED &&
          has_problem("the GPT partition table is damaged"));
    change(512, "X");
    CHECK(look("disk.img") == ERROR_NOT_SUPPORTED &&
          has_problem("the GPT partition table is damaged"));

    /* Entries of 256 bytes: the second is where the third was. */
    make_disk("label: gpt\n2048,2048,L\n4096,4096\n8192,2048\n");
    put("fat.img", 8192);
    change(512 + 84, "\0\x01\0\0");
    CHECK(look("disk.img") == OK && is_at(8192, 2048, 1));
}

static void test_read_error(void)
{
    Image image;

    make_disk("label: gpt\n2048,2048\n");
    put("fat.img", 2048);
    image_open(&image, "disk.img");
    image.bad = 2;
    CHECK(partition_find(&image.sectors, &found) == ERROR_DISK_DAMAGED);
    CHECK(has_problem("cannot read sector 2: disk damaged there"));
    image.bad = 0;
    CHECK(partition_find(&image.sectors, &found) == OK && is_at(2048, 2048, 0));
    image_close(&image);
}

void kernel_main(void)
{
    images_begin();
    run("truncate -s 1M fat.img; mkfs.fat fat.img; truncate -s 2M exfat.img; mkfs.exfat -b 64K exfat.img");
    test_no_table();
    test_mbr();
    test_logical();
    test_gpt();
    test_read_error();
    images_end();
    test_end();
}
