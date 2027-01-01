/* Draws in the picture that doesn't show, shows it, and waits for the frame that has it, again and again: each time all of
 * it in the next color, 1 to 215, so that a picture with two colors was seen half drawn. It sets `pictures` to 2, and
 * leaves it so. Before the first it writes the line "ready" to its `output`, if it has one. It ends with "stop", or after
 * an error, with its number. */
#include "resources.h"

#include <string.h> /* gcc-calls.c has these functions */

#define COLORS 215

typedef struct {
    Block *block; /* open until the end of the program */
    void *pixels;
} Picture;

static Error open_picture(const char *path, Picture *picture)
{
    Error e = block_open(path, OPEN_WRITE, &picture->block);

    return e == OK ? block_map(picture->block, &picture->pixels) : e;
}

/* *size: of each, in bytes. */
static Error open_pictures(Picture pictures[2], size_t *size)
{
    Database *settings;
    uint64_t bytes;

    Error e = db_open("/dev/screen/settings", OPEN_WRITE, &settings, NULL, 0);
    if (e == OK)
        e = db_set_int(settings, "pictures", 2);
    if (e == OK)
        e = db_close(settings); /* flushes */
    if (e == OK)
        e = open_picture("/dev/screen/pixels0", &pictures[0]);
    if (e == OK)
        e = open_picture("/dev/screen/pixels1", &pictures[1]);
    if (e == OK)
        e = block_size(pictures[0].block, &bytes);
    if (e == OK)
        *size = (size_t)bytes;
    return e;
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

static Error tell_ready(void)
{
    Stream *output;
    Error e = get_inherited_stream("output", &output);

    return e == OK ? stream_write(output, "ready\n", 6, NULL, FOREVER) : e == ERROR_NOT_FOUND ? OK : e;
}

/* *stop: the signal came. */
static Error wait_for_frame(Stream *frames, Stream *signals, bool *stop)
{
    Wait waits[2] = { { .handle = HANDLE(frames), .wanted = WAIT_READ }, { .handle = HANDLE(signals), .wanted = WAIT_READ } };
    char signal[16], byte;
    size_t size = 0;

    Error e = res_wait(waits, 2, FOREVER);
    if (e == OK && waits[1].ready)
        e = stream_read(signals, signal, sizeof signal, &size, 0);
    *stop = size == 4 && memcmp(signal, "stop", 4) == 0;
    if (e == OK && !*stop)
        e = stream_read(frames, &byte, 1, NULL, FOREVER);
    return e;
}

int main(void)
{
    Picture pictures[2];
    Stream *frames, *signals;
    size_t size;
    bool stop = false;

    Error e = open_signals(&signals);
    if (e == OK)
        e = open_pictures(pictures, &size);
    if (e == OK)
        e = stream_open("/dev/screen/frames", OPEN_READ, &frames, 0);
    if (e == OK)
        e = tell_ready();
    for (unsigned i = 1; e == OK && !stop; i++) {
        const Picture *hidden = &pictures[i % 2]; /* at first pixels0 shows */

        memset(hidden->pixels, (int)(1 + i % COLORS), size);
        e = res_flush(HANDLE(hidden->block), NULL);
        if (e == OK)
            e = wait_for_frame(frames, signals, &stop);
    }
    return (int)e;
}
