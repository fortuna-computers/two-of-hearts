/* For check_picture of the user tests. Arguments: WIDTH HEIGHT CHECKSUM. It takes a screenshot, and writes one line to its
 * `output`: "same" if the checksum is that of the picture, "different CHECKSUM" with the one that it has, after copying
 * that same picture to /tmp/screenshot, or "size WIDTH HEIGHT" if the screen has another size. After an error, its
 * number.
 *
 * The checksum is the CRC-32 of zlib over the colors as they are seen: for each pixel, line after line, 2 bytes, 0x0RGB,
 * the low one first. The numbers of the colors in the palette don't count. */
#include "resources.h"

#include <string.h> /* gcc-calls.c has these functions */

#define PALETTE_COLORS 256
#define TRIES 3 /* a picture that was replaced before it was copied */

static uint32_t table[256]; /* kernel/crc32.c goes bit by bit, too slow for twice 518 KB */

static void fill_table(void)
{
    for (int i = 0; i < 256; i++) {
        uint32_t crc = (uint32_t)i;
        for (int bit = 0; bit < 8; bit++)
            crc = crc >> 1 ^ (crc & 1 ? 0xedb88320 : 0);
        table[i] = crc;
    }
}

static uint32_t checksum(const uint8_t *pixels, int count, const uint16_t *palette)
{
    uint32_t crc = ~(uint32_t)0;

    for (int i = 0; i < count; i++) {
        const unsigned color = palette[pixels[i]] & 0x0fff;
        crc = table[(crc ^ color) & 0xff] ^ crc >> 8;
        crc = table[(crc ^ color >> 8) & 0xff] ^ crc >> 8;
    }
    return ~crc;
}

static Error save(const void *data, size_t size)
{
    Block *file;

    Error e = block_open("/tmp/screenshot", OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &file);
    if (e != OK)
        return e;
    e = block_write(file, 0, data, size, NULL);
    Error closed = block_close(file);
    return e == OK ? closed : e;
}

static char *add_text(char *to, const char *text)
{
    while (*text)
        *to++ = *text++;
    return to;
}

static char *add_number(char *to, uint32_t number, uint32_t base, int digits_least)
{
    char digits[32];
    int count = 0;

    for (; number || count < digits_least; number /= base)
        digits[count++] = "0123456789abcdef"[number % base];
    while (count)
        *to++ = digits[--count];
    return to;
}

/* base: 10 or 16. Anything that isn't one of its digits ends it. */
static uint32_t read_number(const char *text, uint32_t base)
{
    uint32_t number = 0;

    for (;; text++) {
        const uint32_t digit = *text >= '0' && *text <= '9' ? (uint32_t)(*text - '0')
                             : *text >= 'a' && *text <= 'f' ? (uint32_t)(*text - 'a' + 10)
                             : base;
        if (digit >= base)
            return number;
        number = number * base + digit;
    }
}

static Error screen_size(int *width, int *height)
{
    Database *settings;
    int64_t columns = 0, rows = 0;

    Error e = db_open("/dev/screen/settings", OPEN_READ, &settings, NULL, 0);
    if (e != OK)
        return e;
    e = db_get_int(settings, "width", &columns);
    if (e == OK)
        e = db_get_int(settings, "height", &rows);
    Error closed = db_close(settings);
    *width = (int)columns;
    *height = (int)rows;
    return e == OK ? closed : e;
}

/* Writes the line, without its end, in `line`. */
static Error compare(int width, int height, uint32_t expected, char *line)
{
    Block *shot;
    void *memory;
    uint64_t size;
    int columns, rows;

    Error e = screen_size(&columns, &rows);
    if (e == OK)
        e = block_open("/dev/screen/screenshot", OPEN_READ, &shot);
    if (e != OK)
        return e;
    e = block_size(shot, &size);
    const size_t pixels = (size_t)width * (size_t)height;
    if (e == OK && (columns != width || rows != height || size != pixels + PALETTE_COLORS * sizeof(uint16_t))) {
        line = add_text(line, "size ");
        line = add_number(line, (uint32_t)columns, 10, 1);
        line = add_text(line, " ");
        *add_number(line, (uint32_t)rows, 10, 1) = '\0';
        return block_close(shot);
    }
    if (e == OK)
        e = block_map(shot, &memory);
    if (e == OK) {
        uint16_t palette[PALETTE_COLORS]; /* after the pixels, maybe at an odd address */
        memcpy(palette, (const uint8_t *)memory + pixels, sizeof palette);
        const uint32_t found = checksum(memory, (int)pixels, palette);
        if (found == expected) {
            *add_text(line, "same") = '\0';
        } else {
            e = save(memory, (size_t)size);
            line = add_text(line, "different ");
            *add_number(line, found, 16, 8) = '\0';
        }
    }
    Error closed = block_close(shot);
    return e == OK ? closed : e;
}

int main(int argc, char **argv)
{
    Stream *output;
    char line[32];

    if (argc != 4)
        return ERROR_BAD_REQUEST;
    Error e = get_inherited_stream("output", &output);
    if (e != OK)
        return (int)e;
    fill_table();
    for (int i = 0; i < TRIES; i++) {
        e = compare((int)read_number(argv[1], 10), (int)read_number(argv[2], 10), read_number(argv[3], 16), line);
        if (e != ERROR_GONE)
            break;
    }
    if (e == OK) {
        char *end = line;
        while (*end)
            end++;
        *end++ = '\n';
        e = stream_write(output, line, (size_t)(end - line), NULL, FOREVER);
    }
    return (int)e;
}
