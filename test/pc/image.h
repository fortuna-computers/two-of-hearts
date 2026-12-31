/* Shared by the tests of the card's files: an image file as Sectors, and the PC's tools that make
 * and check images. All in a temporary folder, `folder`, which images_end removes. */
#ifndef TEST_IMAGE_H
#define TEST_IMAGE_H

#include <fcntl.h>
#include <stdarg.h>
#include <stdlib.h>
#include <unistd.h>

#include "fs/sectors.h"
#include "test.h"

static char folder[] = "/tmp/two-of-hearts-image-XXXXXX";

typedef struct {
    Sectors sectors;
    int fd;
    uint64_t bad;    /* reading this sector fails, unless 0 */
    unsigned writes; /* how many were asked */
    unsigned failing_write; /* this one of them fails, unless 0 */
} Image;

static inline Error image_read(Sectors *s, uint64_t sector, uint32_t count, void *to)
{
    Image *image = (Image *)s;
    size_t size = (size_t)count * SECTOR_SIZE;

    if (sector >= s->count || count > s->count - sector)
        return ERROR_BAD_REQUEST;
    if (image->bad && image->bad >= sector && image->bad < sector + count) {
        memset(to, 0xee, size); /* a real disk may leave anything there too */
        return ERROR_DISK_DAMAGED;
    }
    return pread(image->fd, to, size, (off_t)(sector * SECTOR_SIZE)) == (ssize_t)size
               ? OK : ERROR_NO_ANSWER;
}

static inline Error image_write(Sectors *s, uint64_t sector, uint32_t count, const void *from)
{
    Image *image = (Image *)s;
    size_t size = (size_t)count * SECTOR_SIZE;

    image->writes++;
    if (image->writes == image->failing_write)
        return ERROR_DISK_DAMAGED;
    if (sector >= s->count || count > s->count - sector)
        return ERROR_BAD_REQUEST;
    return pwrite(image->fd, from, size, (off_t)(sector * SECTOR_SIZE)) == (ssize_t)size
               ? OK : ERROR_NO_ANSWER;
}

static inline Error image_flush(Sectors *s)
{
    (void)s;
    return OK;
}

static inline void images_begin(void)
{
    CHECK(mkdtemp(folder) != NULL);
}

/* Runs a command in the folder; its output is seen only if it fails. */
static inline __attribute__((format(printf, 1, 2))) void run(const char *format, ...)
{
    char command[600], line[1000];
    va_list args;

    va_start(args, format);
    vsnprintf(command, sizeof command, format, args);
    va_end(args);
    snprintf(line, sizeof line,
             "cd %s && export PATH=$PATH:/usr/sbin:/sbin && { %s; } >output 2>&1 || "
             "{ cat output; exit 1; }", folder, command);
    if (system(line) != 0) {
        snprintf(line, sizeof line, "failed: %s\n", command);
        test_print(line);
        CHECK(false);
    }
}

static inline void image_open(Image *image, const char *name)
{
    char path[100];

    snprintf(path, sizeof path, "%s/%s", folder, name);
    *image = (Image){ .sectors = { .read = image_read, .write = image_write,
                                   .flush = image_flush } };
    image->fd = open(path, O_RDWR);
    CHECK(image->fd >= 0);
    image->sectors.count = (uint64_t)lseek(image->fd, 0, SEEK_END) / SECTOR_SIZE;
}

static inline void image_close(Image *image)
{
    close(image->fd);
}

#define IMAGE_FIRST 63 /* where format_card starts the partition */

/* The partition copied out, only where the image has data: dd would read all of the 64 GB. */
static inline void image_check_with_fsck(Image *image, bool is_exfat)
{
    static uint8_t data[1 << 16];
    const off_t start = IMAGE_FIRST * SECTOR_SIZE;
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

static inline void images_end(void)
{
    char command[100];

    snprintf(command, sizeof command, "rm -r %s", folder);
    CHECK(system(command) == 0);
}

#endif
