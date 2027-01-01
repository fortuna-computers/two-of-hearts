/* What mp3 does with an error of the file's stream, which no real file gives on demand. So source.c and mp3.c are
 * compiled into this program, which doesn't use the library, with a read that fails when told.
 * test/kernel/soundfiles.c starts it. */
#include <stdlib.h>
#include <string.h>

#include "res2h/res2h.h"
#include "soundfiles-need.h"

static Error failing_read(Stream *stream, void *to, size_t size, size_t *got, uint32_t limit_ms);

#define res2h_stream_read failing_read
#include "soundfiles/source.c"
#include "soundfiles/mp3.c"
#undef res2h_stream_read

#define MUSIC "/rom/sounds/happy-adventure.mp3"
#define PIECE 1152

static size_t good_bytes; /* what is read before the error */
static Error fails_with;

static Error failing_read(Stream *stream, void *to, size_t size, size_t *got, uint32_t limit_ms)
{
    if (fails_with != OK && !good_bytes) {
        Error e = fails_with;

        fails_with = OK; /* only once */
        *got = 0;
        return e;
    }
    if (fails_with != OK && size > good_bytes)
        size = good_bytes;

    Error e = res2h_stream_read(stream, to, size, got, limit_ms);

    if (fails_with != OK)
        good_bytes -= *got;
    return e;
}

static void fail_after(size_t bytes, Error e)
{
    good_bytes = bytes;
    fails_with = e;
}

/* Reads it all, going on after errors. *sum depends on every sample and its place. */
static long read_all(Mp3File *m, uint32_t *sum, int *errors)
{
    static int16_t piece[PIECE * 2];
    long frames = 0;
    size_t got;
    Error e;

    *sum = 0;
    *errors = 0;
    while ((e = mp3_read(m, piece, PIECE, &got)) != ERROR_STREAM_END && *errors < 10) {
        if (e != OK)
            ++*errors;
        for (size_t i = 0; i < got * 2; i++)
            *sum = *sum * 31 + (uint16_t)piece[i];
        frames += (long)got;
    }
    return frames;
}

static int errors(void)
{
    Mp3File *m = (Mp3File *)8;
    uint32_t clean, sum;
    int errors;

    /* While opening. */
    fail_after(0, ERROR_GONE);
    NEED(mp3_open(MUSIC, &m, NULL) == ERROR_GONE && !m);
    fail_after(100, ERROR_GONE);
    NEED(mp3_open(MUSIC, &m, NULL) == ERROR_GONE && !m);

    NEED(mp3_open(MUSIC, &m, NULL) == OK);

    long frames = read_all(m, &clean, &errors);

    NEED(frames > 0 && !errors);

    /* Halfway: the error comes once, and then the rest, with nothing lost. */
    NEED(mp3_seek(m, 0) == OK);
    fail_after(100000, ERROR_GONE);
    NEED(read_all(m, &sum, &errors) == frames && errors == 1 && sum == clean);

    /* In a seek it is the seek's, and reading goes on. */
    static int16_t piece[PIECE * 2];
    size_t got;

    fail_after(0, ERROR_GONE);
    NEED(mp3_seek(m, 100000) == ERROR_GONE && mp3_tell(m) == 100000);
    NEED(mp3_read(m, piece, PIECE, &got) == OK && got == PIECE);
    mp3_close(m);
    return 0;
}

int main(void)
{
    return errors();
}
