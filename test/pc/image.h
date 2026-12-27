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

static inline void images_end(void)
{
    char command[100];

    snprintf(command, sizeof command, "rm -r %s", folder);
    CHECK(system(command) == 0);
}

#endif
