/* mp3, by a program that uses soundfiles.1, with the files of test/sound-files: test/kernel/soundfiles.c starts it.
 * The first argument is a letter that says which test. Returns 0, or the line of the first thing that wasn't as it
 * should, which it also logs. Most of it is from Ace of Clubs' test_mp3.c. */
#include <stdlib.h>
#include <string.h>

#include "res2h/res2h.h"
#include "soundfiles-need.h"
#include "soundfiles/mp3.h"

#define BAD   ((Mp3File *)8)
#define PIECE 1152

static const char *const small[] = { "/rom/sounds/cbr_info.mp3", "/rom/sounds/cbr_stereo.mp3",
                                     "/rom/sounds/vbr_xing.mp3", "/rom/sounds/mpeg2.mp3", "/rom/sounds/id3.mp3" };
#define SMALL      (sizeof small / sizeof small[0])
#define CBR_INFO   small[0]
#define CBR_STEREO small[1]
#define VBR        small[2]
#define MPEG2      small[3]
#define ID3        small[4]
#define MUSIC      "/rom/sounds/happy-adventure.mp3"

typedef struct {
    long frames; /* -1: it didn't end as it should */
    int peak;
    int16_t *all; /* if wanted; else NULL */
} Read;

/* All of it, `step` frames at a time. */
static Read read_all(Mp3File *m, int channels, size_t step, bool keep)
{
    int16_t *piece = malloc(step * (size_t)channels * 2);
    Read r = { 0 };
    size_t got = 0, room = 0;
    Error e;

    while ((e = mp3_read(m, piece, step, &got)) == OK && got) {
        size_t samples = got * (size_t)channels, have = (size_t)r.frames * (size_t)channels;

        for (size_t i = 0; i < samples; i++)
            if (abs(piece[i]) > r.peak)
                r.peak = abs(piece[i]);
        if (keep && have + samples > room) {
            room = (have + samples) * 2;
            r.all = realloc(r.all, room * 2);
        }
        if (keep)
            memcpy(r.all + have, piece, samples * 2);
        r.frames += (long)got;
    }
    free(piece);
    if (e != ERROR_STREAM_END || got)
        r.frames = -1;
    return r;
}

static bool all_zero(const int16_t *p, size_t n)
{
    while (n--)
        if (*p++)
            return false;
    return true;
}

static int info_frame(void)
{
    Mp3File *m = BAD;
    Mp3Info i;

    NEED(mp3_open(CBR_INFO, &m, &i) == OK);
    NEED(i.rate == 44100 && i.channels == 2 && i.exact && !i.vbr && i.kbps >= 126 && i.kbps <= 130);
    NEED(i.frames && i.frames % 1152 == 0);

    Read r = read_all(m, 2, 1000, false);

    NEED(r.frames == (long)i.frames && r.peak > 8000); /* the Info frame isn't given */
    NEED(mp3_tell(m) == i.frames);
    mp3_close(m);
    return 0;
}

static int estimate(void)
{
    Mp3File *m;
    Mp3Info i;

    NEED(mp3_open(CBR_STEREO, &m, &i) == OK && !i.exact && !i.vbr && i.channels == 2 && i.kbps == 128);

    Read r = read_all(m, 2, PIECE, false);

    NEED(r.frames > 0 && labs(r.frames - (long)i.frames) <= 2 * PIECE);
    mp3_close(m);
    return 0;
}

static int vbr_and_mpeg2(void)
{
    Mp3File *m;
    Mp3Info i;

    NEED(mp3_open(VBR, &m, &i) == OK && i.vbr && i.exact && i.channels == 1 && i.rate == 44100);
    NEED(read_all(m, 1, 500, false).frames == (long)i.frames);
    mp3_close(m);

    NEED(mp3_open(MPEG2, &m, &i) == OK && i.rate == 22050 && i.channels == 1);
    NEED(i.frames && i.frames % 576 == 0);
    NEED(read_all(m, 1, 576, false).frames == (long)i.frames);
    mp3_close(m);
    return 0;
}

/* The whole file in memory from malloc, or NULL. */
static uint8_t *load(const char *path, size_t *size)
{
    Stream *file;
    uint64_t end;

    if (res2h_stream_open(path, OPEN_READ, &file, FOREVER) != OK)
        return NULL;
    if (res2h_stream_move(file, 0, FROM_END, &end) != OK || res2h_stream_move(file, 0, FROM_START, NULL) != OK)
        return NULL;

    uint8_t *all = malloc((size_t)end);
    size_t have = 0, got;

    while (have < end && res2h_stream_read(file, all + have, (size_t)end - have, &got, FOREVER) == OK)
        have += got;
    res2h_stream_close(file);
    *size = have;
    return have == end ? all : NULL;
}

static int tags(void)
{
    Mp3File *plain, *tagged;
    Mp3Info a, b;

    NEED(mp3_open(CBR_INFO, &plain, &a) == OK && mp3_open(ID3, &tagged, &b) == OK);
    NEED(a.frames == b.frames && a.rate == b.rate && a.channels == b.channels);
    NEED(read_all(tagged, 2, PIECE, false).frames == (long)b.frames);
    mp3_close(plain);
    mp3_close(tagged);

    size_t n;
    uint8_t *d = load(ID3, &n); /* the tags are really there */

    NEED(d && n > 128 && !memcmp(d + n - 128, "TAG", 3) && !memcmp(d, "ID3", 3));
    free(d);
    return 0;
}

static int pieces_and_memory(void)
{
    for (size_t k = 0; k < SMALL; k++) {
        Mp3File *m, *in_memory;
        Mp3Info i, j;
        size_t size;
        uint8_t *d = load(small[k], &size);

        NEED(d && mp3_open(small[k], &m, &i) == OK && mp3_open_memory(d, size, &in_memory, &j) == OK);
        NEED(i.rate == j.rate && i.channels == j.channels && i.frames == j.frames && i.kbps == j.kbps &&
             i.vbr == j.vbr && i.exact == j.exact);

        Read big = read_all(m, i.channels, 100000, true);

        NEED(mp3_seek(m, 0) == OK);

        Read odd = read_all(m, i.channels, 7, true), memory = read_all(in_memory, i.channels, 1, true);
        size_t bytes = (size_t)big.frames * (size_t)i.channels * 2;

        NEED(big.frames > 0 && big.frames == odd.frames && big.frames == memory.frames);
        NEED(!memcmp(big.all, odd.all, bytes) && !memcmp(big.all, memory.all, bytes));
        free(big.all);
        free(odd.all);
        free(memory.all);
        mp3_close(m);
        mp3_close(in_memory);
        free(d);
    }
    return 0;
}

static int seek_in(const char *path)
{
    static int16_t first[PIECE * 2], again[PIECE * 2], piece[PIECE * 2];
    Mp3File *m;
    Mp3Info i;
    size_t got;

    NEED(mp3_open(path, &m, &i) == OK);
    NEED(mp3_read(m, first, PIECE, &got) == OK && got == PIECE);
    NEED(mp3_seek(m, 0) == OK && mp3_tell(m) == 0);
    NEED(mp3_read(m, again, PIECE, &got) == OK && got == PIECE);
    NEED(!memcmp(first, again, PIECE * (size_t)i.channels * 2));

    uint32_t middle = i.frames / 2;

    NEED(mp3_seek(m, middle) == OK && mp3_tell(m) == middle);
    NEED(mp3_read(m, piece, PIECE, &got) == OK && got == PIECE);
    NEED(!all_zero(piece, PIECE * (size_t)i.channels) && mp3_tell(m) == middle + PIECE);
    /* What is left after a seek is about what should be. */
    NEED(labs(read_all(m, i.channels, 1000, false).frames - (long)(i.frames - middle - PIECE)) <= 3 * PIECE);

    NEED(mp3_seek(m, i.frames + 5000) == OK && mp3_tell(m) == i.frames);
    got = 9;
    NEED(mp3_read(m, piece, PIECE, &got) == ERROR_STREAM_END && got == 0);
    got = 9;
    NEED(mp3_read(m, piece, 0, &got) == OK && got == 0);
    NEED(mp3_seek(m, 100) == OK && mp3_read(m, piece, 10, &got) == OK && got == 10); /* back from the end */
    mp3_close(m);
    return 0;
}

static int seeks(void)
{
    const char *const paths[] = { CBR_STEREO /* by proportion */, VBR /* by the table */, CBR_INFO };

    for (size_t i = 0; i < 3; i++) {
        int line = seek_in(paths[i]);

        if (line)
            return line;
    }
    return 0;
}

static int errors(void)
{
    static uint8_t zeros[65536 + 1024];
    static const uint8_t wav[64] = "RIFF\x24\0\0\0WAVEfmt \x10\0\0\0\x01\0\x01\0\x44\xac\0\0\x88\x58\x01\0\x02\0\x10\0data";
    static const char text[] = "hello, this is not an mp3 file at all\n";
    Mp3File *m = BAD;

    NEED(mp3_open_memory(wav, sizeof wav, &m, NULL) == ERROR_SOUND_FORMAT && !m);
    NEED(mp3_open_memory(text, sizeof text - 1, &m, NULL) == ERROR_SOUND_FORMAT);
    NEED(mp3_open_memory(zeros, sizeof zeros, &m, NULL) == ERROR_SOUND_FORMAT);
    NEED(mp3_open_memory(zeros, 0, &m, NULL) == ERROR_SOUND_FORMAT);
    m = BAD;
    NEED(mp3_open_memory(NULL, 10, &m, NULL) == ERROR_BAD_REQUEST && !m);
    m = BAD;
    NEED(mp3_open("/rom/sounds/nothing.mp3", &m, NULL) == ERROR_FILE_NOT_FOUND && !m);
    NEED(mp3_open("/tmp", &m, NULL) != OK && !m);

    /* Cut in the middle of a frame: the whole frames play, with no error. */
    size_t size, got;
    uint8_t *d = load(CBR_INFO, &size);
    static int16_t piece[PIECE * 2];
    Mp3Info i;

    NEED(d && mp3_open_memory(d, size - 100, &m, &i) == OK);

    long n = read_all(m, 2, PIECE, false).frames;

    NEED(n > 0 && n < (long)i.frames && n >= (long)i.frames - 3 * PIECE);
    NEED(mp3_read(m, piece, PIECE, &got) == ERROR_STREAM_END);
    mp3_close(m);
    free(d);
    mp3_close(NULL);
    return 0;
}

/* The numbers are those of Ace's reader on the PC. */
static int music(void)
{
    static int16_t first[PIECE * 2], piece[PIECE * 2];
    Mp3File *m;
    Mp3Info i;
    size_t got;

    NEED(mp3_open(MUSIC, &m, &i) == OK);
    NEED(i.rate == 44100 && i.channels == 2 && i.exact && i.frames == 2063232);
    NEED(mp3_read(m, first, PIECE, &got) == OK && got == PIECE && mp3_seek(m, 0) == OK);

    Read r = read_all(m, 2, PIECE, false);

    NEED(r.frames == 814464 && r.peak == 29557);
    /* The middle of what the file has, since it is cut: the middle of what it says is past its end. */
    NEED(mp3_seek(m, 814464 / 2) == OK && mp3_read(m, piece, PIECE, &got) == OK && got == PIECE);
    NEED(!all_zero(piece, PIECE * 2));
    NEED(mp3_seek(m, i.frames / 2) == OK && mp3_read(m, piece, PIECE, &got) == ERROR_STREAM_END);
    NEED(mp3_seek(m, 0) == OK && mp3_read(m, piece, PIECE, &got) == OK && got == PIECE);
    NEED(!memcmp(piece, first, sizeof piece));
    mp3_close(m);
    return 0;
}

/* Opens and reads what may be anything: only a crash, or a reader that never ends, is wrong. */
static bool survives(const uint8_t *d, size_t size)
{
    static int16_t piece[PIECE * 2];
    Mp3File *m;
    Mp3Info i;
    size_t got;

    if (mp3_open_memory(d, size, &m, &i) != OK)
        return true;

    long pieces = 0;

    while (pieces < 10000 && mp3_read(m, piece, PIECE, &got) == OK)
        pieces++;
    mp3_seek(m, i.frames / 2);
    mp3_read(m, piece, PIECE, &got);
    mp3_close(m);
    return pieces < 10000;
}

static uint32_t next_random(uint32_t *state)
{
    *state = *state * 1103515245 + 12345;
    return *state >> 8;
}

static int damaged(void)
{
    static uint8_t noise[1000];
    uint32_t state = 1;

    for (size_t i = 0; i < sizeof noise; i++)
        noise[i] = (uint8_t)next_random(&state);
    NEED(survives(noise, sizeof noise));

    const char *const paths[] = { CBR_INFO, VBR };

    for (int f = 0; f < 2; f++) {
        size_t size;
        uint8_t *good = load(paths[f], &size), *bad = malloc(size);

        NEED(good && bad);
        for (int round = 0; round < 100; round++) {
            memcpy(bad, good, size);
            for (uint32_t n = 1 + next_random(&state) % 20; n; n--) {
                /* Half of them in the first frame, where the headers are. */
                size_t at = next_random(&state) % (round & 1 ? 500 : (uint32_t)size);

                bad[at] = (uint8_t)next_random(&state);
            }
            NEED(survives(bad, size));
        }
        free(good);
        free(bad);
    }
    return 0;
}

int main(int argc, char **argv)
{
    switch (argc > 1 ? argv[1][0] : 0) {
    case 'i': return info_frame();
    case 'e': return estimate();
    case 'v': return vbr_and_mpeg2();
    case 't': return tags();
    case 'p': return pieces_and_memory();
    case 's': return seeks();
    case 'E': return errors();
    case 'm': return music();
    case 'd': return damaged();
    default: return fail(__LINE__);
    }
}
