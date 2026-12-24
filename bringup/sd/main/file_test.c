#include "file_test.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"

#include "card.h"

#define PATH CARD_PATH "/twohtest.bin"
#define BLOCK_COUNT (FILE_SIZE / FILE_BLOCK_SIZE)
#define BLOCK_WORDS (FILE_BLOCK_SIZE / sizeof(uint32_t))
#define DMA_ALIGNMENT 128 // the longest cache line
#define ROOM_NEEDED (32 * 1024 * 1024)

static bool file_failed(const char *what)
{
    printf("FAILED: %s %s: %s\n", what, PATH, strerror(errno));
    return false;
}

static double mb_per_s(int64_t us)
{
    return (double)FILE_SIZE / us;
}

static uint32_t next_noise(uint32_t noise)
{
    noise ^= noise << 13;
    noise ^= noise >> 17;
    noise ^= noise << 5;
    return noise;
}

// All blocks hold the same noise, except for the first word: its number plus the seed.
static void fill_with_noise(uint32_t *block)
{
    uint32_t noise = 1;
    for (int i = 0; i < BLOCK_WORDS; i++)
        block[i] = noise = next_noise(noise);
}

static bool check_block(const uint32_t *block, int number, uint32_t seed)
{
    uint32_t noise = 1;
    for (int i = 0; i < BLOCK_WORDS; i++) {
        noise = next_noise(noise);
        const uint32_t want = i == 0 ? number + seed : noise;
        if (block[i] == want)
            continue;
        const uint8_t *got_bytes = (const uint8_t *)&block[i];
        const uint8_t *want_bytes = (const uint8_t *)&want;
        int b = 0;
        while (got_bytes[b] == want_bytes[b])
            b++;
        printf("FAILED: wrong data at byte %u: 0x%02x instead of 0x%02x%s\n",
               (unsigned)(number * FILE_BLOCK_SIZE + i * sizeof(uint32_t) + b), got_bytes[b],
               want_bytes[b], i == 0 ? " (the block's mark: a misplaced or old block)" : "");
        return false;
    }
    return true;
}

bool file_check_room(void)
{
    struct stat st;
    if (stat(PATH, &st) == 0) {
        if (st.st_size > FILE_SIZE) {
            printf("FAILED: %s has %ld bytes, so it is not ours: rename or delete it\n", PATH,
                   (long)st.st_size);
            return false;
        }
        printf("%s was left by an interrupted run: replacing it\n", PATH);
    } else if (errno != ENOENT) {
        return file_failed("looking for");
    }

    uint64_t total, free_bytes;
    esp_err_t err = esp_vfs_fat_info(CARD_PATH, &total, &free_bytes);
    if (err != ESP_OK) {
        printf("FAILED: reading the free space: %s\n", esp_err_to_name(err));
        return false;
    }
    printf("space: %.1f MB, %.1f free\n", total / 1e6, free_bytes / 1e6);
    if (free_bytes < ROOM_NEEDED) {
        printf("FAILED: less than 32 MB free\n");
        return false;
    }
    return true;
}

void *file_alloc_block(uint32_t caps)
{
    return heap_caps_aligned_alloc(DMA_ALIGNMENT, FILE_BLOCK_SIZE, caps);
}

// Short of a block, errno may be left from before, so it is set here.
static bool transfer_ok(ssize_t done)
{
    if (done >= 0 && done != FILE_BLOCK_SIZE)
        errno = EIO;
    return done == FILE_BLOCK_SIZE;
}

bool file_write(void *block, uint32_t seed, double *speed)
{
    fill_with_noise(block);
    int64_t start = esp_timer_get_time();
    int fd = open(PATH, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return file_failed("creating");
    bool ok = true;
    for (int i = 0; ok && i < BLOCK_COUNT; i++) {
        *(uint32_t *)block = i + seed;
        ok = transfer_ok(write(fd, block, FILE_BLOCK_SIZE));
    }
    ok = ok && fsync(fd) == 0;
    if (!ok)
        file_failed("writing");
    if (close(fd) != 0 && ok)
        ok = file_failed("closing");
    *speed = mb_per_s(esp_timer_get_time() - start);
    return ok;
}

bool file_read(void *block, double *speed)
{
    int64_t start = esp_timer_get_time();
    int fd = open(PATH, O_RDONLY);
    if (fd < 0)
        return file_failed("opening");
    bool ok = true;
    for (int i = 0; ok && i < BLOCK_COUNT; i++)
        ok = transfer_ok(read(fd, block, FILE_BLOCK_SIZE));
    if (!ok)
        file_failed("reading");
    close(fd);
    *speed = mb_per_s(esp_timer_get_time() - start);
    return ok;
}

bool file_compare(void *block, uint32_t seed)
{
    int fd = open(PATH, O_RDONLY);
    if (fd < 0)
        return file_failed("opening");
    bool ok = true;
    for (int i = 0; ok && i < BLOCK_COUNT; i++) {
        // So that a read that delivers nothing can't pass with the block before.
        memset(block, 0, FILE_BLOCK_SIZE);
        ok = transfer_ok(read(fd, block, FILE_BLOCK_SIZE));
        if (!ok)
            file_failed("reading");
        ok = ok && check_block(block, i, seed);
    }
    close(fd);
    return ok;
}

bool file_delete(void)
{
    if (unlink(PATH) != 0 && errno != ENOENT)
        return file_failed("deleting");
    return true;
}
