/* Screenshots: the smallest PNG that every program reads, not compressed. */
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "log.h"
#include "pc.h"

/* The most that zlib's format allows in a block that isn't compressed. */
#define BLOCK_MAX 65535

/* A PNG chunk being written: everything goes through put(), which keeps its checksum. */
typedef struct {
    FILE *file;
    uint32_t crc;
} Png;

static void put(Png *png, const void *data, size_t size)
{
    const uint8_t *p = data;

    fwrite(data, 1, size, png->file); /* ferror() tells at the end */
    for (size_t i = 0; i < size; i++) {
        png->crc ^= p[i];
        for (int bit = 0; bit < 8; bit++)
            png->crc = png->crc & 1 ? png->crc >> 1 ^ 0xedb88320 : png->crc >> 1;
    }
}

static void put_u32(Png *png, uint32_t n)
{
    put(png, (uint8_t[]){ n >> 24, n >> 16 & 255, n >> 8 & 255, n & 255 }, 4);
}

static void begin_chunk(Png *png, const char *type, size_t size)
{
    put_u32(png, (uint32_t)size);
    png->crc = 0xffffffff; /* the checksum doesn't cover the size */
    put(png, type, 4);
}

static void end_chunk(Png *png)
{
    put_u32(png, ~png->crc);
}

static uint32_t adler32(const uint8_t *data, size_t size)
{
    uint32_t a = 1, b = 0;

    for (size_t i = 0; i < size; i++) {
        a = (a + data[i]) % 65521;
        b = (b + a) % 65521;
    }
    return b << 16 | a;
}

/* zlib's format: a header, blocks with their size, a checksum. */
static void put_image_data(Png *png, const uint8_t *data, size_t size)
{
    size_t blocks = (size + BLOCK_MAX - 1) / BLOCK_MAX;

    begin_chunk(png, "IDAT", 2 + blocks * 5 + size + 4);
    put(png, (uint8_t[]){ 0x78, 0x01 }, 2);
    for (size_t done = 0; done < size;) {
        uint16_t n = size - done < BLOCK_MAX ? (uint16_t)(size - done) : BLOCK_MAX;
        bool last = done + n == size;
        uint16_t inverse = (uint16_t)~n;

        put(png, (uint8_t[]){ last, n & 255, n >> 8, inverse & 255, inverse >> 8 }, 5);
        put(png, data + done, n);
        done += n;
    }
    put_u32(png, adler32(data, size));
    end_chunk(png);
}

static void write_png(FILE *file, const Snapshot *s, const uint8_t *lines, size_t size)
{
    Png png = { .file = file };

    put(&png, "\x89PNG\r\n\x1a\n", 8);
    begin_chunk(&png, "IHDR", 13);
    put_u32(&png, s->width);
    put_u32(&png, s->height);
    put(&png, (uint8_t[]){ 8 /* bits */, 2 /* RGB */, 0, 0, 0 }, 5);
    end_chunk(&png);
    put_image_data(&png, lines, size);
    begin_chunk(&png, "IEND", 0);
    end_chunk(&png);
}

/* PNG wants a zero before each line: "no filter". NULL without memory. */
static uint8_t *make_lines(const Snapshot *s, size_t *size)
{
    size_t line = (size_t)s->width * 3;

    *size = (line + 1) * s->height;
    uint8_t *lines = calloc(1, *size);
    for (unsigned y = 0; lines && y < s->height; y++)
        memcpy(lines + y * (line + 1) + 1, s->rgb + y * line, line);
    return lines;
}

/* Writes it under another name first, so that nobody sees half a file. NULL, or the error. */
static const char *save(const Snapshot *s, const char *path)
{
    char unfinished[PATH_MAX];
    size_t size;
    uint8_t *lines = make_lines(s, &size);

    if (!lines)
        return "not enough memory";
    snprintf(unfinished, sizeof unfinished, "%s/screenshot.unfinished", folder_path());
    FILE *file = fopen(unfinished, "we");
    bool good = file != NULL;
    if (file) {
        write_png(file, s, lines, size);
        good = !ferror(file);
        good = fclose(file) == 0 && good;
    }
    free(lines);
    if (good && rename(unfinished, path) == 0)
        return NULL;
    return strerror(errno);
}

static void save_error(const char *path, const char *error)
{
    FILE *file = fopen(path, "we");

    if (file) {
        fprintf(file, "%s\n", error);
        fclose(file);
    }
}

void screenshot_save(void)
{
    char path[PATH_MAX], error_path[PATH_MAX];
    const char *error = "the screen shows nothing: no mode has been set";
    Snapshot s;

    snprintf(path, sizeof path, "%s/screenshot.png", folder_path());
    snprintf(error_path, sizeof error_path, "%s/screenshot.error", folder_path());
    if (screen_snapshot(&s)) {
        error = save(&s, path);
        free(s.rgb);
    }
    if (error) {
        log_error("platform", "no screenshot: %s", error);
        unlink(path); /* not to be taken for the new one */
        save_error(error_path, error);
    } else {
        unlink(error_path);
        log_info("platform", "screenshot in %s", path);
    }
}
