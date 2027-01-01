/* mod, by a program that uses soundfiles.1, with the files of test/sound-files: test/kernel/soundfiles.c starts it.
 * The first argument is a letter that says which test. Returns 0, or the line of the first thing that wasn't as it
 * should, which it also logs. Most of it is from Ace of Clubs' test_mod.c. */
#include <stdlib.h>
#include <string.h>

#include "res2h/res2h.h"
#include "soundfiles-need.h"
#include "soundfiles/mod.h"

#define BAD   ((ModFile *)8)
#define PIECE 1152

#define TONE  "/rom/sounds/tone.mod" /* 16 rows of 6 ticks of 882 frames, 4 channels */
#define TRUNC "/rom/sounds/trunc.mod" /* tone.mod without its last 8 bytes */
#define MUSIC "/rom/sounds/heatwave-cruise.mod"

#define TONE_FRAMES (16u * 6 * 882)
#define HEADER      1084

typedef struct {
    long frames; /* -1: it didn't end as it should */
    int peak;
    int16_t *all; /* if wanted; else NULL */
} Read;

/* All of it, `step` frames at a time. */
static Read read_all(ModFile *m, size_t step, bool keep)
{
    int16_t *piece = malloc(step * 4);
    Read r = { 0 };
    size_t got = 0, room = 0;
    Error e;

    while ((e = mod_read(m, piece, step, &got)) == OK && got) {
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

static int tone(void)
{
    ModFile *m = BAD;
    ModInfo i;
    int16_t frame[2];
    size_t got = 9;

    NEED(mod_open(TONE, &m, &i) == OK);
    NEED(i.rate == 44100 && i.channels == 2 && i.mod_channels == 4 && i.frames == TONE_FRAMES);
    NEED(!strcmp(i.title, "tone test"));
    NEED(mod_read(m, frame, 0, &got) == OK && got == 0);

    Read r = read_all(m, 1001, false);

    NEED(r.frames == TONE_FRAMES && r.peak > 0 && r.peak < 32767);
    got = 9;
    NEED(mod_read(m, frame, 1, &got) == ERROR_STREAM_END && got == 0);
    NEED(mod_tell(m) == i.frames);
    mod_close(m);
    mod_close(NULL);
    NEED(mod_open(TONE, &m, NULL) == OK);
    mod_close(m);
    return 0;
}

/* Of a file with this path: 0 if it doesn't open. */
static uint32_t frames_of(const char *path, int *channels)
{
    ModFile *m;
    ModInfo i;

    if (mod_open(path, &m, &i) != OK)
        return 0;
    if (channels)
        *channels = i.mod_channels;
    mod_close(m);
    return i.frames;
}

/* Speed, tempo, jumps and more channels; and samples cut short in a file. */
static int lengths(void)
{
    int channels = 0;

    NEED(frames_of("/rom/sounds/speed.mod", NULL) == 8u * 3 * 882 + 8u * 3 * 735);
    NEED(frames_of("/rom/sounds/jump.mod", NULL) == (64u + 8) * 6 * 882);
    NEED(frames_of("/rom/sounds/six.mod", &channels) == TONE_FRAMES && channels == 6);
    NEED(frames_of(TRUNC, NULL) == TONE_FRAMES);
    return 0;
}

static int errors(void)
{
    static uint8_t zeros[HEADER], big[HEADER], text[2000];
    size_t size, cut;
    uint8_t *good = load(TONE, &size), *short_one = load(TRUNC, &cut);
    ModFile *m = BAD;

    NEED(good && short_one);
    NEED(mod_open_memory(short_one, cut, &m, NULL) == ERROR_SOUND_FORMAT && !m);
    NEED(mod_open_memory(good, 100, &m, NULL) == ERROR_SOUND_FORMAT);
    NEED(mod_open_memory(zeros, sizeof zeros, &m, NULL) == ERROR_SOUND_FORMAT);
    m = BAD;
    NEED(mod_open_memory(NULL, 10, &m, NULL) == ERROR_BAD_REQUEST && !m);

    /* A header that says over 4 MB of samples and patterns. */
    memcpy(big, good, sizeof big);
    for (int i = 1; i < 32; i++)
        big[i * 30 + 12] = big[i * 30 + 13] = 0xff;
    big[952] = 127; /* 128 patterns */
    NEED(mod_open_memory(big, sizeof big, &m, NULL) == ERROR_FILE_TOO_BIG);
    NEED(put_file("/tmp/big.mod", big, sizeof big));
    NEED(mod_open("/tmp/big.mod", &m, NULL) == ERROR_FILE_TOO_BIG);

    memset(text, 'x', sizeof text);
    NEED(put_file("/tmp/text.mod", text, sizeof text));
    NEED(mod_open("/tmp/text.mod", &m, NULL) == ERROR_SOUND_FORMAT);
    NEED(put_file("/tmp/short.mod", good, 100));
    NEED(mod_open("/tmp/short.mod", &m, NULL) == ERROR_SOUND_FORMAT);
    m = BAD;
    NEED(mod_open("/rom/sounds/nothing.mod", &m, NULL) == ERROR_FILE_NOT_FOUND && !m);
    NEED(mod_open("/tmp", &m, NULL) != OK && !m);

    /* None of those left the reader taken. */
    NEED(mod_open_memory(good, size, &m, NULL) == OK);
    mod_close(m);
    free(good);
    free(short_one);
    return 0;
}

/* Patterns, unlike samples, can't be cut. */
static int cut_pattern(void)
{
    size_t size;
    uint8_t *good = load(TONE, &size);
    ModFile *m = BAD;

    NEED(good && put_file("/tmp/cut.mod", good, HEADER + 100));
    NEED(mod_open("/tmp/cut.mod", &m, NULL) == ERROR_SOUND_FORMAT && !m);
    free(good);
    return 0;
}

static Error from_thread;
static int thread_done;

static void open_too(void *data)
{
    ModFile *m;

    from_thread = mod_open(data, &m, NULL);
    if (from_thread == OK)
        mod_close(m);
    __atomic_store_n(&thread_done, 1, __ATOMIC_RELEASE);
}

static int busy(void)
{
    static char path[] = TONE;
    size_t size;
    uint8_t *good = load(TONE, &size);
    ModFile *m, *second = BAD;

    NEED(good && mod_open_memory(good, size, &m, NULL) == OK);
    NEED(mod_open(TONE, &second, NULL) == ERROR_IN_USE && !second);
    second = BAD;
    NEED(mod_open_memory(good, size, &second, NULL) == ERROR_IN_USE && !second);
    NEED(thread_start("other", open_too, path, 32 * 1024, NULL) == OK);
    while (!__atomic_load_n(&thread_done, __ATOMIC_ACQUIRE))
        sleep_ms(1);
    NEED(from_thread == ERROR_IN_USE);
    /* The first one still plays, and after its close there is room again. */
    NEED(read_all(m, PIECE, false).frames == TONE_FRAMES);
    mod_close(m);
    NEED(mod_open(TONE, &m, NULL) == OK);
    mod_close(m);
    free(good);
    return 0;
}

/* One pattern, slow, in all 127 places of the song: 5 hours. */
static int over_an_hour(void)
{
    static uint8_t module[HEADER + 4 * 4 * 64] = { 0 };
    ModFile *m = BAD;

    module[950] = 127; /* places in the song, all of pattern 0 */
    memcpy(module + 1080, "M.K.", 4);
    module[HEADER + 2] = 0x0f; /* the first row: speed 31 ... */
    module[HEADER + 3] = 31;
    module[HEADER + 6] = 0x0f; /* ... and tempo 32 */
    module[HEADER + 7] = 32;
    NEED(mod_open_memory(module, sizeof module, &m, NULL) == ERROR_SOUND_FORMAT && !m);

    ModInfo i;

    module[950] = 2;
    NEED(mod_open_memory(module, sizeof module, &m, &i) == OK && i.frames > 44100u * 60);
    mod_close(m);
    return 0;
}

static int seeks(void)
{
    ModFile *m;
    ModInfo i;

    NEED(mod_open(TONE, &m, &i) == OK);

    Read whole = read_all(m, 777, true);

    NEED(whole.frames == (long)i.frames);

    /* To the middle: the tick at or before the frame, and from there the same samples as the first time. */
    uint32_t target = 40000;

    NEED(mod_seek(m, target) == OK);

    uint32_t at = mod_tell(m);

    NEED(at <= target && at + 882 > target && at % 882 == 0);

    Read rest = read_all(m, 500, true);

    NEED(rest.frames == (long)(i.frames - at));
    NEED(!memcmp(rest.all, whole.all + 2 * (size_t)at, (size_t)rest.frames * 4));
    free(rest.all);

    NEED(mod_seek(m, 0) == OK && mod_tell(m) == 0);
    rest = read_all(m, 4096, true);
    NEED(rest.frames == (long)i.frames && !memcmp(rest.all, whole.all, (size_t)rest.frames * 4));
    free(rest.all);

    int16_t frame[2];
    size_t got;

    NEED(mod_seek(m, UINT32_MAX) == OK && mod_tell(m) == i.frames);
    NEED(mod_read(m, frame, 1, &got) == ERROR_STREAM_END);
    free(whole.all);
    mod_close(m);
    return 0;
}

/* The numbers are those of Ace's reader on the PC. */
static int music(void)
{
    static int16_t first[PIECE * 2], piece[PIECE * 2];
    ModFile *m;
    ModInfo i;
    size_t got;

    NEED(mod_open(MUSIC, &m, &i) == OK);
    NEED(i.rate == 44100 && i.channels == 2 && i.mod_channels == 4 && i.frames == 3725568);
    NEED(mod_read(m, first, PIECE, &got) == OK && got == PIECE && mod_seek(m, 0) == OK);

    Read r = read_all(m, PIECE, false);

    NEED(r.frames == 3725568 && r.peak == 26225);
    NEED(mod_seek(m, i.frames / 2) == OK && mod_tell(m) <= i.frames / 2 && mod_tell(m) > i.frames / 2 - 2000);
    NEED(mod_read(m, piece, PIECE, &got) == OK && got == PIECE);

    bool sounds = false;

    for (size_t k = 0; k < PIECE * 2; k++)
        sounds = sounds || piece[k];
    NEED(sounds);
    NEED(mod_seek(m, 0) == OK && mod_read(m, piece, PIECE, &got) == OK && got == PIECE);
    NEED(!memcmp(piece, first, sizeof piece));
    mod_close(m);
    return 0;
}

/* Opens and reads what may be anything: only a crash, or a reader that never ends, is wrong. Of a long song only the
 * start and the middle are read, which is enough for a broken note to be played. */
static bool survives(const uint8_t *d, size_t size)
{
    static int16_t piece[PIECE * 2];
    ModFile *m;
    ModInfo i;
    size_t got;

    Error e = mod_open_memory(d, size, &m, &i);

    if (e != OK)
        return e != ERROR_IN_USE;
    for (int n = 0; n < 50 && mod_read(m, piece, PIECE, &got) == OK; n++) {
    }
    mod_seek(m, i.frames / 2);
    for (int n = 0; n < 50 && mod_read(m, piece, PIECE, &got) == OK; n++) {
    }
    mod_close(m);
    return true;
}

static uint32_t next_random(uint32_t *state)
{
    *state = *state * 1103515245 + 12345;
    return *state >> 8;
}

static int damaged(void)
{
    static uint8_t noise[HEADER + 1000];
    uint32_t state = 1;

    for (size_t i = 0; i < sizeof noise; i++)
        noise[i] = (uint8_t)next_random(&state);
    NEED(survives(noise, sizeof noise));
    memcpy(noise + 1080, "M.K.", 4);
    NEED(survives(noise, sizeof noise));

    const char *const paths[] = { TONE, MUSIC };

    for (int f = 0; f < 2; f++) {
        size_t size;
        uint8_t *good = load(paths[f], &size), *bad = malloc(size);

        NEED(good && bad);
        for (int round = 0; round < 100; round++) {
            memcpy(bad, good, size);
            for (uint32_t n = 1 + next_random(&state) % 20; n; n--) {
                /* Half of them in the header and the first pattern, where the lengths and the effects are. */
                size_t at = next_random(&state) % (round & 1 ? HEADER + 1000u : (uint32_t)size);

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
    case 't': return tone();
    case 'l': return lengths();
    case 'e': return errors();
    case 'c': return cut_pattern();
    case 'b': return busy();
    case 'h': return over_an_hour();
    case 's': return seeks();
    case 'm': return music();
    case 'd': return damaged();
    default: return fail(__LINE__);
    }
}
