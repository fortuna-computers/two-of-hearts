/* xmfile, by a program that uses soundfiles.1, with the files of test/sound-files: test/kernel/soundfiles.c starts it.
 * The first argument is a letter that says which test. Returns 0, or the line of the first thing that wasn't as it
 * should, which it also logs. Much of it is from Ace of Clubs' test_xmfile.c. */
#include <stdlib.h>
#include <string.h>

#include "res2h/res2h.h"
#include "soundfiles-need.h"
#include "soundfiles/xmfile.h"

#define BAD   ((XmFile *)8)
#define PIECE 1152

#define TONE  "/rom/sounds/tone.xm"  /* 2 channels, 16 rows */
#define JUMP  "/rom/sounds/jump.xm"  /* 8 rows, and 4 up to a jump back */
#define TRUNC "/rom/sounds/trunc.xm" /* tone.xm without its last 40 bytes */
#define MUSIC "/rom/sounds/my-street.xm"

#define ROW    5292u /* frames: 6 ticks of 882 */
#define HEADER 336   /* bytes of a file, before its patterns */

#ifdef __SANITIZE_ADDRESS__ /* make test-memory, where playing is too slow for a whole song */
#define CHECKED true
#else
#define CHECKED false
#endif

#define JUMP_ROW_8 434 /* where jump.xm has the first channel of this row */

/* Where things are in tone.xm. */
#define PLACES       64
#define CHANNELS     68
#define TEMPO        76
#define BEATS        78
#define PATTERN      HEADER
#define INSTRUMENT   (PATTERN + 9 + 16 * 2 * 5)
#define SAMPLE       (INSTRUMENT + 263)

typedef struct {
    long frames; /* -1: it didn't end as it should */
    int peak;
    int16_t *all; /* if wanted; else NULL */
} Read;

/* All of it, `step` frames at a time. */
static Read read_all(XmFile *m, size_t step, bool keep)
{
    int16_t *piece = malloc(step * 4);
    Read r = { 0 };
    size_t got = 0, room = 0;
    Error e;

    while ((e = xmf_read(m, piece, step, &got)) == OK && got) {
        size_t samples = got * 2, have = (size_t)r.frames * 2;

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

static bool put_file(const char *path, const void *from, size_t size)
{
    Block *file;

    if (res2h_block_open(path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &file) != OK)
        return false;

    Error e = res2h_block_write(file, 0, from, size, NULL);

    return res2h_block_close(file) == OK && e == OK;
}

static bool about(uint32_t a, uint32_t b, uint32_t most)
{
    return (a > b ? a - b : b - a) <= most;
}

static uint64_t energy(const int16_t *samples, size_t frames)
{
    uint64_t sum = 0;

    for (size_t i = 0; i < 2 * frames; i++)
        sum += (uint64_t)((int64_t)samples[i] * samples[i]) / 1024;
    return sum;
}

static int tone(void)
{
    XmFile *x = BAD;
    XmInfo i;
    int16_t frame[2];
    size_t got = 9;

    NEED(xmf_open(TONE, &x, &i) == OK);
    NEED(i.rate == 44100 && i.channels == 2 && i.xm_channels == 2 && about(i.frames, 16 * ROW, 100));
    NEED(!strcmp(i.title, "tone test"));
    NEED(xmf_read(x, frame, 0, &got) == OK && got == 0);

    Read r = read_all(x, 1001, true);

    NEED(r.frames == (long)i.frames && r.peak < 32767 && energy(r.all, i.frames) > 1000);
    free(r.all);
    got = 9;
    NEED(xmf_read(x, frame, 1, &got) == ERROR_STREAM_END && got == 0);
    NEED(xmf_tell(x) == i.frames);
    xmf_close(x);
    xmf_close(NULL);

    NEED(xmf_open(JUMP, &x, &i) == OK && about(i.frames, 12 * ROW, 100));
    xmf_close(x);
    NEED(xmf_open(TRUNC, &x, &i) == OK && about(i.frames, 16 * ROW, 100));
    xmf_close(x);
    return 0;
}

static int errors(void)
{
    static uint8_t mod[1084], text[2000];
    size_t size;
    uint8_t *good = load(TONE, &size);
    XmFile *x = BAD;

    NEED(good);
    NEED(xmf_open_memory(NULL, 10, &x, NULL) == ERROR_BAD_REQUEST && !x);
    memcpy(mod + 1080, "M.K.", 4);
    x = BAD;
    NEED(xmf_open_memory(mod, sizeof mod, &x, NULL) == ERROR_SOUND_FORMAT && !x);
    NEED(xmf_open_memory("hello", 5, &x, NULL) == ERROR_SOUND_FORMAT);
    NEED(xmf_open_memory(good, 0, &x, NULL) == ERROR_SOUND_FORMAT);
    good[58] = 3; /* version 1.03 */
    NEED(xmf_open_memory(good, size, &x, NULL) == ERROR_SOUND_FORMAT);
    good[58] = 4;

    /* The size is looked at first: nothing is read past the end of `good`. In the file it is all zeros but the last. */
    Block *big;

    x = BAD;
    NEED(xmf_open_memory(good, (8 << 20) + 1, &x, NULL) == ERROR_FILE_TOO_BIG && !x);
    NEED(res2h_block_open("/tmp/big.xm", OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &big) == OK);
    NEED(res2h_block_write(big, 8 << 20, "x", 1, NULL) == OK && res2h_block_close(big) == OK);
    NEED(xmf_open("/tmp/big.xm", &x, NULL) == ERROR_FILE_TOO_BIG);
    NEED(res2h_remove("/tmp/big.xm") == OK);

    memset(text, 'x', sizeof text);
    NEED(put_file("/tmp/text.xm", text, sizeof text));
    NEED(xmf_open("/tmp/text.xm", &x, NULL) == ERROR_SOUND_FORMAT);
    x = BAD;
    NEED(xmf_open("/rom/sounds/nothing.xm", &x, NULL) == ERROR_FILE_NOT_FOUND && !x);
    NEED(xmf_open("/tmp", &x, NULL) != OK && !x);

    /* What was read isn't needed after the open. */
    NEED(xmf_open_memory(good, size, &x, NULL) == OK);
    memset(good, 0xff, size);
    free(good);
    NEED(read_all(x, PIECE, false).peak > 0);
    xmf_close(x);
    return 0;
}

/* Cut anywhere after its header it opens, and what is missing is silent. */
static int cut(void)
{
    size_t size;
    uint8_t *good = load(TONE, &size);

    NEED(good);
    for (size_t length = 1; length < size; length += length > HEADER - 3 && length < HEADER + 12 ? 1 : CHECKED ? 29 : 7) {
        uint8_t *part = malloc(length); /* exactly this size, for make test-memory */
        XmFile *x = BAD;

        memcpy(part, good, length);

        Error e = xmf_open_memory(part, length, &x, NULL);

        free(part);
        NEED(e == (length < HEADER ? ERROR_SOUND_FORMAT : OK));
        if (e == OK)
            NEED(read_all(x, 4096, false).frames > 0);
        xmf_close(x);
    }
    free(good);
    return 0;
}

/* tone.xm with one or two bytes changed: what opening it returns. If it opens, it is also read. */
static Error changed(size_t at, unsigned value, size_t at2, unsigned value2)
{
    size_t size;
    uint8_t *d = load(TONE, &size);
    XmFile *x;

    d[at] = (uint8_t)value;
    d[at2] = (uint8_t)value2;

    Error e = xmf_open_memory(d, size, &x, NULL);

    free(d);
    if (e == OK && read_all(x, PIECE, false).frames <= 0)
        e = ERROR_STREAM_END;
    xmf_close(x);
    return e;
}

/* What libxm itself would stumble on: library/soundfiles/xm-repair.c. */
static int repairs(void)
{
    NEED(changed(PLACES, 0, PLACES, 0) == ERROR_SOUND_FORMAT);
    NEED(changed(CHANNELS, 0, CHANNELS, 0) == ERROR_SOUND_FORMAT);
    NEED(changed(CHANNELS + 1, 1, CHANNELS, 0) == ERROR_SOUND_FORMAT); /* 256 */
    NEED(changed(BEATS, 0, BEATS, 0) == ERROR_SOUND_FORMAT);
    NEED(changed(PATTERN + 3, 0x7f, PATTERN + 3, 0x7f) == ERROR_SOUND_FORMAT); /* the length of its header */
    NEED(changed(PATTERN + 2, 0x10, PATTERN + 2, 0x10) == OK);                 /* ... past the end of the file */
    NEED(changed(PATTERN + 6, 2, PATTERN + 6, 2) == ERROR_SOUND_FORMAT);       /* over 256 rows */
    NEED(changed(PATTERN + 7, 0, PATTERN + 6, 9) == OK);                       /* no notes, and too many rows */
    NEED(changed(INSTRUMENT, 28, INSTRUMENT + 1, 0) == ERROR_SOUND_FORMAT);
    NEED(changed(INSTRUMENT + 28, 1, INSTRUMENT + 28, 1) == OK);               /* 257 samples */
    NEED(changed(INSTRUMENT + 235, 9, INSTRUMENT + 235, 9) == OK);             /* the wave of its vibrato */
    NEED(changed(SAMPLE, 63, SAMPLE + 14, 0x11) == OK);                        /* 16 bits, and half a sample */
    NEED(changed(SAMPLE + 3, 0xff, SAMPLE + 3, 0xff) == ERROR_SOUND_FORMAT);
    NEED(changed(SAMPLE + 7, 0xff, SAMPLE + 11, 0xff) == OK);                  /* a loop outside */
    return 0;
}

/* One pattern in all places of the song, slow: 2.7 hours. */
static int over_an_hour(void)
{
    size_t size;
    uint8_t *d = load(TONE, &size);
    XmFile *x = BAD;
    XmInfo i;

    NEED(d);
    d[TEMPO] = 31;
    d[BEATS] = 32;
    d[PLACES] = 255;
    NEED(xmf_open_memory(d, size, &x, &i) == ERROR_SOUND_FORMAT && !x);
    d[PLACES] = 2;
    NEED(xmf_open_memory(d, size, &x, &i) == OK && i.frames > 44100u * 60);
    xmf_close(x);
    free(d);
    return 0;
}

static int seeks(void)
{
    XmFile *x;
    XmInfo i;
    int16_t frame[2];
    size_t got;

    NEED(xmf_open(TONE, &x, &i) == OK);

    Read whole = read_all(x, 777, true);

    /* To the middle: as loud as it was there. */
    uint32_t to = i.frames / 2;

    NEED(xmf_seek(x, to) == OK && xmf_tell(x) == to);

    Read rest = read_all(x, 500, true);
    uint64_t now = energy(rest.all, i.frames - to), before = energy(whole.all + 2 * (size_t)to, i.frames - to);

    NEED(rest.frames == (long)(i.frames - to));
    NEED(before && now > before * 9 / 10 && now < before * 11 / 10);
    free(rest.all);

    NEED(xmf_seek(x, 0) == OK && xmf_tell(x) == 0);
    rest = read_all(x, 4096, true);
    NEED(rest.frames == (long)i.frames && !memcmp(rest.all, whole.all, i.frames * (size_t)4));
    free(rest.all);

    NEED(xmf_seek(x, UINT32_MAX) == OK && xmf_tell(x) == i.frames);
    NEED(xmf_read(x, frame, 1, &got) == ERROR_STREAM_END);
    free(whole.all);
    xmf_close(x);
    return 0;
}

/* After a jump into the middle of a tick, the next note comes when it should: the samples are those of the first time,
 * moved by about 1 ms at most. Without xm_change_sample_rate it was up to 20. */
static int seek_is_exact(void)
{
    static int16_t again[2 * 4000];
    const uint32_t to = 8 * ROW - 600;
    size_t size, got;
    uint8_t *song = load(JUMP, &size);
    XmFile *x;
    uint64_t least = UINT64_MAX;
    int moved = 1000;

    NEED(song);
    memcpy(song + JUMP_ROW_8, song + HEADER + 9, 2); /* the note of the first row, and its instrument, again */
    NEED(xmf_open_memory(song, size, &x, NULL) == OK);
    free(song);

    Read whole = read_all(x, PIECE, true);

    NEED(whole.frames > (long)to + 5000);
    NEED(xmf_seek(x, to) == OK && xmf_read(x, again, 4000, &got) == OK && got == 4000);
    xmf_close(x);
    /* Within half of a wave, which is 337 frames. */
    for (int by = -160; by <= 160; by++) {
        uint64_t apart = 0;

        for (int k = 1000; k < 3800; k++)
            apart += (uint64_t)abs(again[2 * k] - whole.all[2 * ((int)to + k + by)]);
        if (apart < least) {
            least = apart;
            moved = by;
        }
    }
    free(whole.all);
    NEED(abs(moved) <= 50);
    return 0;
}

/* Two at once give what each gives alone. */
static int two(void)
{
    static int16_t piece[400];
    XmFile *a, *b;
    size_t got;

    NEED(xmf_open(TONE, &a, NULL) == OK && xmf_open(JUMP, &b, NULL) == OK);

    Read alone_a = read_all(a, 1000, true), alone_b = read_all(b, 1000, true);

    NEED(xmf_seek(a, 0) == OK && xmf_seek(b, 0) == OK);
    for (int i = 0; i < 300; i++) {
        NEED(xmf_read(a, piece, 200, &got) == OK && got == 200);
        NEED(!memcmp(piece, alone_a.all + 400 * i, sizeof piece));
        NEED(xmf_read(b, piece, 200, &got) == OK && got == 200);
        NEED(!memcmp(piece, alone_b.all + 400 * i, sizeof piece));
    }
    free(alone_a.all);
    free(alone_b.all);
    xmf_close(a);
    xmf_close(b);
    return 0;
}

/* The numbers are those of Ace's reader on the PC. */
static int music(void)
{
    static int16_t first[PIECE * 2], piece[PIECE * 2];
    XmFile *x;
    XmInfo i;
    size_t got;

    NEED(xmf_open(MUSIC, &x, &i) == OK);
    NEED(i.xm_channels == 8 && about(i.frames, 9412527, 100) && !strcmp(i.title, "My Street"));
    NEED(xmf_read(x, first, PIECE, &got) == OK && got == PIECE && xmf_seek(x, 0) == OK);

    if (!CHECKED) {
        Read r = read_all(x, PIECE, false);

        NEED(r.frames == (long)i.frames && about((uint32_t)r.peak, 17499, 175));
    }
    NEED(xmf_seek(x, i.frames / 2) == OK && xmf_tell(x) == i.frames / 2);
    NEED(xmf_read(x, piece, PIECE, &got) == OK && got == PIECE && energy(piece, PIECE));
    NEED(xmf_seek(x, 0) == OK && xmf_read(x, piece, PIECE, &got) == OK && got == PIECE);
    NEED(!memcmp(piece, first, sizeof piece));
    xmf_close(x);
    return 0;
}

#define PIECES (CHECKED ? 10 : 50)
#define JUMPS  (CHECKED ? 5u : 60u) /* seconds, at most */

/* Opens and reads what may be anything: only a crash, or a reader that never ends, is wrong. Of a long song only the
 * start and a piece after at most a minute are read, which is enough for a broken note to be played. */
static void survive(const uint8_t *d, size_t size)
{
    static int16_t piece[PIECE * 2];
    XmFile *x;
    XmInfo i;
    size_t got;

    if (xmf_open_memory(d, size, &x, &i) != OK)
        return;
    for (int n = 0; n < PIECES && xmf_read(x, piece, PIECE, &got) == OK; n++) {
    }
    xmf_seek(x, i.frames / 2 < JUMPS * 44100 ? i.frames / 2 : JUMPS * 44100);
    for (int n = 0; n < PIECES && xmf_read(x, piece, PIECE, &got) == OK; n++) {
    }
    xmf_close(x);
}

static uint32_t next_random(uint32_t *state)
{
    *state = *state * 1103515245 + 12345;
    return *state >> 8;
}

static int damaged(void)
{
    static const struct {
        const char *path;
        int rounds;
    } files[] = { { TONE, CHECKED ? 75 : 300 }, { JUMP, CHECKED ? 50 : 200 }, { MUSIC, CHECKED ? 5 : 50 } };
    static uint8_t noise[2000];
    uint32_t state = 1;

    for (size_t i = 0; i < sizeof noise; i++)
        noise[i] = (uint8_t)next_random(&state);
    survive(noise, sizeof noise);
    memcpy(noise, "Extended Module: ", 17);
    noise[37] = 0x1a;
    noise[58] = 4;
    noise[59] = 1;
    survive(noise, sizeof noise);

    for (size_t f = 0; f < sizeof files / sizeof *files; f++) {
        size_t size;
        uint8_t *good = load(files[f].path, &size), *bad = malloc(size);

        NEED(good && bad);
        for (int round = 0; round < files[f].rounds; round++) {
            memcpy(bad, good, size);
            for (uint32_t n = 1 + next_random(&state) % 20; n; n--) {
                /* Half of them in the header and the first pattern, where the lengths and the effects are. */
                size_t most = round & 1 && size > HEADER + 600 ? HEADER + 600 : size;

                bad[next_random(&state) % most] = (uint8_t)next_random(&state);
            }
            survive(bad, size);
        }
        free(good);
        free(bad);
    }
    return 0;
}

int main(int argc, char **argv)
{
    switch (argc > 1 ? argv[1][0] : 0) {
    case 't': return tone();
    case 'e': return errors();
    case 'c': return cut();
    case 'r': return repairs();
    case 'h': return over_an_hour();
    case 's': return seeks();
    case 'x': return seek_is_exact();
    case '2': return two();
    case 'm': return music();
    case 'd': return damaged();
    default: return fail(__LINE__);
    }
}
