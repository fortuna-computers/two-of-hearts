/* Maps /dev/screen/pixels0 and palette, and draws 16 vertical bars, each in a color of its own, the numbers 240 to 255 of
 * the palette. Then it writes the line "ready" to its `output`, and waits for "stop". After an error, its number. */
#include "resources.h"

#include <string.h> /* gcc-calls.c has these functions */

#define BARS 16
#define FIRST_COLOR 240

static Error map(const char *path, void **memory)
{
    Block *block; /* open until the end of the program */
    Error e = block_open(path, OPEN_WRITE, &block);

    return e == OK ? block_map(block, memory) : e;
}

static Error draw(void)
{
    Database *settings;
    void *pixels, *palette;
    int64_t width, height;

    Error e = db_open("/dev/screen/settings", OPEN_READ, &settings, NULL, 0);
    if (e == OK)
        e = db_get_int(settings, "width", &width);
    if (e == OK)
        e = db_get_int(settings, "height", &height);
    if (e == OK)
        e = db_close(settings);
    if (e == OK)
        e = map("/dev/screen/pixels0", &pixels);
    if (e == OK)
        e = map("/dev/screen/palette", &palette);
    if (e != OK)
        return e;

    for (int i = 0; i < BARS; i++)
        ((uint16_t *)palette)[FIRST_COLOR + i] = (uint16_t)(i << 8 | (15 - i) << 4 | 8); /* 0x0RGB */
    const int columns = (int)width, rows = (int)height; /* the board has no division of 64 bits */
    for (int y = 0; y < rows; y++)
        for (int x = 0; x < columns; x++)
            ((uint8_t *)pixels)[y * columns + x] = (uint8_t)(FIRST_COLOR + x * BARS / columns);
    return OK;
}

static Error open_signals(Stream **signals)
{
    char path[32] = "/proc/", digits[12];
    size_t count = 0, size = 6;

    for (int number = process_own()->number; number; number /= 10)
        digits[count++] = (char)('0' + number % 10);
    while (count)
        path[size++] = digits[--count];
    memcpy(path + size, "/signals", sizeof "/signals");
    return stream_open(path, OPEN_READ, signals, 0);
}

int main(void)
{
    Stream *output, *signals;
    char signal[16];
    size_t size = 0;

    Error e = get_inherited_stream("output", &output);
    if (e == OK)
        e = open_signals(&signals);
    if (e == OK)
        e = draw();
    if (e == OK)
        e = stream_write(output, "ready\n", 6, NULL, FOREVER);
    while (e == OK && !(size == 4 && memcmp(signal, "stop", 4) == 0))
        e = stream_read(signals, signal, sizeof signal, &size, FOREVER);
    return (int)e;
}
