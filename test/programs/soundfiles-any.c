/* audiofile, by a program that uses soundfiles.1, with the files of test/sound-files: test/kernel/soundfiles.c starts
 * it. The first argument is a letter that says which test. Returns 0, or the line of the first thing that wasn't as it
 * should, which it also logs. Much of it is from Ace of Clubs' test_audiofile.c. */
#include <stdlib.h>
#include <string.h>

#include "soundfiles.h"
#include "soundfiles/audiofile.h"
#include "soundfiles/midifile.h"
#include "soundfiles/mod.h"
#include "soundfiles/mp3.h"
#include "soundfiles/wavfile.h"
#include "soundfiles/xmfile.h"

#define BAD    ((AudioFile *)8)
#define SOUNDS "/rom/sounds/"
#define PIECE  1152
#define MOST   (2 * 44100) /* frames compared at the start of a file, which may be long */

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

/* ---- The same as the format's own reader ---- */

/* What was read of a file: its first MOST frames, and a piece after a jump. The jump is to a quarter: at the middle
 * that its header says, happy-adventure.mp3, which was cut, has nothing. */
typedef struct {
    Error opened;
    size_t frames, later;
    uint32_t told;
    int channels;
    int16_t start[2 * MOST], jumped[2 * PIECE];
} Samples;

#define TAKE(prefix, File, Info)                                                                           \
    static void take_##prefix(const char *path, const uint8_t *from, size_t size, Samples *s)                   \
    {                                                                                                           \
        File *f;                                                                                                \
        Info i;                                                                                                 \
        size_t got;                                                                                             \
                                                                                                                \
        s->opened = path ? prefix##_open(path, &f, &i) : prefix##_open_memory(from, size, &f, &i);              \
        s->frames = s->later = 0;                                                                               \
        if (s->opened != OK)                                                                                    \
            return;                                                                                             \
        s->channels = i.channels;                                                                               \
        while (s->frames < MOST) {                                                                              \
            size_t room = MOST - s->frames < PIECE ? MOST - s->frames : PIECE;                                  \
                                                                                                                \
            if (prefix##_read(f, s->start + s->frames * (size_t)i.channels, room, &got) != OK)                  \
                break;                                                                                          \
            s->frames += got;                                                                                   \
        }                                                                                                       \
        prefix##_seek(f, i.frames / 4);                                                                         \
        s->told = prefix##_tell(f);                                                                             \
        if (prefix##_read(f, s->jumped, PIECE, &got) == OK)                                                     \
            s->later = got;                                                                                     \
        prefix##_close(f);                                                                                      \
    }

TAKE(wavfile, WavFile, WavInfo)
TAKE(mp3, Mp3File, Mp3Info)
TAKE(mod, ModFile, ModInfo)
TAKE(xmf, XmFile, XmInfo)
TAKE(af, AudioFile, AudioInfo)

typedef void Take(const char *path, const uint8_t *from, size_t size, Samples *s);

/* Both ways of opening, each with the format's reader and with audiofile, one after the other: only one MOD can be
 * open. */
static int as_its_reader(const char *path, Take *reader)
{
    static Samples own, any;
    size_t size;
    uint8_t *bytes = load(path, &size);

    NEED(bytes);
    for (int memory = 0; memory < 2; memory++) {
        const char *name = memory ? NULL : path;

        reader(name, bytes, size, &own);
        take_af(name, bytes, size, &any);
        NEED(any.opened == own.opened);
        if (own.opened != OK)
            continue;
        NEED(any.channels == own.channels && any.frames == own.frames && own.frames > 0);
        NEED(!memcmp(any.start, own.start, own.frames * (size_t)own.channels * 2));
        NEED(any.told == own.told && any.later == own.later && own.later > 0);
        NEED(!memcmp(any.jumped, own.jumped, own.later * (size_t)own.channels * 2));
    }
    free(bytes);
    return 0;
}

/* A mono WAV of 16 bits at 8,000 Hz, of `frames` frames that count from 0. */
static Blob ramp(unsigned frames)
{
    static int16_t samples[2000];

    for (unsigned i = 0; i < frames; i++)
        samples[i] = (int16_t)i;
    return make(pcm(1, 16, 8000), samples, frames * 2, frames * 2);
}

static int every_file(void)
{
    static const struct {
        const char *name;
        Take *reader;
        AudioFileType type;
    } files[] = {
        { "cbr_info.mp3", take_mp3, AUDIOFILE_MP3 },
        { "cbr_stereo.mp3", take_mp3, AUDIOFILE_MP3 },
        { "happy-adventure.mp3", take_mp3, AUDIOFILE_MP3 },
        { "id3.mp3", take_mp3, AUDIOFILE_MP3 },
        { "mpeg2.mp3", take_mp3, AUDIOFILE_MP3 },
        { "vbr_xing.mp3", take_mp3, AUDIOFILE_MP3 },
        { "heatwave-cruise.mod", take_mod, AUDIOFILE_MOD },
        { "jump.mod", take_mod, AUDIOFILE_MOD },
        { "six.mod", take_mod, AUDIOFILE_MOD },
        { "speed.mod", take_mod, AUDIOFILE_MOD },
        { "tone.mod", take_mod, AUDIOFILE_MOD },
        { "trunc.mod", take_mod, AUDIOFILE_MOD },
        { "jump.xm", take_xmf, AUDIOFILE_XM },
        { "my-street.xm", take_xmf, AUDIOFILE_XM },
        { "tone.xm", take_xmf, AUDIOFILE_XM },
        { "trunc.xm", take_xmf, AUDIOFILE_XM },
    };
    static const char *const midi[] = { SOUNDS "bach-fugue.mid", SOUNDS "bach-prelude.mid" };
    const size_t count = sizeof files / sizeof *files;

    for (size_t f = 0; f < count; f++) {
        char path[64] = SOUNDS;
        AudioFile *a;
        AudioInfo i;

        strcat(path, files[f].name);
        PASS(as_its_reader(path, files[f].reader));
        NEED(af_open(path, &a, &i) == OK && i.type == files[f].type);
        af_close(a);
    }
    for (size_t f = 0; f < sizeof midi / sizeof *midi; f++) {
        size_t size;
        uint8_t *bytes = load(midi[f], &size);
        AudioFile *a = BAD;
        MidiFile *m;

        NEED(af_open(midi[f], &a, NULL) == ERROR_SOUND_FORMAT && !a);
        NEED(bytes && af_open_memory(bytes, size, &a, NULL) == ERROR_SOUND_FORMAT);
        NEED(midifile_open(midi[f], &m, NULL) == OK);
        midifile_close(m);
        free(bytes);
    }

    /* A new file of test/sound-files must come here too. */
    Database *folder;
    Keys *keys;
    char name[64];
    DbValue value = { 0 }; /* no room for a text: none is asked for */
    size_t there = 0;

    NEED(res2h_db_open("/rom/sounds", OPEN_READ, &folder, NULL, 0) == OK);
    NEED(res2h_db_keys_start(folder, "", &keys) == OK);
    while (res2h_db_keys_next(keys, name, sizeof name, &value) == OK)
        there++;
    res2h_db_keys_end(keys);
    res2h_db_close(folder);
    NEED(there == count + sizeof midi / sizeof *midi);

    /* There is no WAV among them. */
    Blob b = ramp(2000);

    NEED(put_file("/tmp/ramp.wav", b.p, b.n) == OK);
    free(b.p);
    PASS(as_its_reader("/tmp/ramp.wav", take_wavfile));
    return 0;
}

/* ---- What it says of a file ---- */

static bool same_info(const AudioInfo *a, AudioInfo b)
{
    return a->type == b.type && a->rate == b.rate && a->channels == b.channels && a->frames == b.frames &&
           a->exact == b.exact && a->file_bits == b.file_bits && a->file_float == b.file_float &&
           a->file_channels == b.file_channels && a->kbps == b.kbps && a->module_channels == b.module_channels;
}

static int fields(void)
{
    AudioFile *a;
    AudioInfo i;
    Blob b = ramp(1000);

    memset(&i, 0xff, sizeof i); /* every field must be set */
    NEED(af_open_memory(b.p, b.n, &a, &i) == OK);
    NEED(same_info(&i, (AudioInfo){ AUDIOFILE_WAV, 8000, 1, 1000, true, 16, false, 1, 0, 0 }));
    af_close(a);
    free(b.p);

    static const float two[6] = { 0 };

    b = make((Format){ 3, 3, 22050, 32, 12, 0 }, two, sizeof two, sizeof two);
    NEED(af_open_memory(b.p, b.n, &a, &i) == OK);
    NEED(same_info(&i, (AudioInfo){ AUDIOFILE_WAV, 22050, 2, 2, true, 32, true, 3, 0, 0 }));
    af_close(a);
    free(b.p);

    static const char *const mp3s[] = { SOUNDS "cbr_info.mp3", SOUNDS "cbr_stereo.mp3", SOUNDS "id3.mp3",
                                        SOUNDS "mpeg2.mp3" };

    for (size_t f = 0; f < sizeof mp3s / sizeof *mp3s; f++) {
        Mp3File *m;
        Mp3Info mi;

        NEED(mp3_open(mp3s[f], &m, &mi) == OK);
        mp3_close(m);
        memset(&i, 0xff, sizeof i);
        NEED(af_open(mp3s[f], &a, &i) == OK);
        NEED(same_info(&i, (AudioInfo){ AUDIOFILE_MP3, mi.rate, mi.channels, mi.frames, mi.exact, 0, false,
                                        mi.channels, mi.kbps, 0 }));
        NEED(mi.kbps > 0 && mi.exact == (f != 1)); /* only cbr_stereo.mp3 has no frame count */
        af_close(a);
    }

    static const struct {
        const char *path;
        int channels;
    } mods[] = { { SOUNDS "tone.mod", 4 }, { SOUNDS "six.mod", 6 } };

    for (size_t f = 0; f < 2; f++) {
        ModFile *m;
        ModInfo mi;

        NEED(mod_open(mods[f].path, &m, &mi) == OK);
        mod_close(m);
        memset(&i, 0xff, sizeof i);
        NEED(af_open(mods[f].path, &a, &i) == OK);
        NEED(same_info(&i, (AudioInfo){ AUDIOFILE_MOD, 44100, 2, mi.frames, true, 0, false, 0, 0, mods[f].channels }));
        af_close(a);
    }

    XmFile *x;
    XmInfo xi;

    NEED(xmf_open(SOUNDS "tone.xm", &x, &xi) == OK);
    xmf_close(x);
    memset(&i, 0xff, sizeof i);
    NEED(af_open(SOUNDS "tone.xm", &a, &i) == OK);
    NEED(same_info(&i, (AudioInfo){ AUDIOFILE_XM, 44100, 2, xi.frames, false, 0, false, 0, 0, 2 }));
    NEED(xi.frames > 80000 && xi.frames < 90000);
    af_close(a);
    return 0;
}

/* Read, seek and tell reach the format's reader. */
static int passes(void)
{
    static int16_t piece[2 * 256];
    AudioFile *a, *second;
    AudioInfo i;
    size_t got = 9;
    Blob b = ramp(2000);

    NEED(af_open_memory(b.p, b.n, &a, NULL) == OK);
    NEED(af_tell(a) == 0 && af_read(a, piece, 0, &got) == OK && got == 0);
    NEED(af_read(a, piece, 256, &got) == OK && got == 256 && af_tell(a) == 256);
    NEED(af_seek(a, 600) == OK && af_tell(a) == 600);
    NEED(af_read(a, piece, 1, &got) == OK && got == 1 && piece[0] == 600 && af_tell(a) == 601);
    NEED(af_seek(a, UINT32_MAX) == OK && af_tell(a) == 2000);
    got = 9;
    NEED(af_read(a, piece, 1, &got) == ERROR_STREAM_END && got == 0);
    af_close(a);
    free(b.p);

    /* A MOD jumps to the tick at or before the frame, and only one can be open. */
    NEED(af_open(SOUNDS "tone.mod", &a, &i) == OK && i.frames > 20000);
    NEED(af_seek(a, 20000) == OK && af_tell(a) <= 20000 && af_tell(a) > 20000 - 1500);
    second = BAD;
    NEED(af_open(SOUNDS "six.mod", &second, NULL) == ERROR_IN_USE && !second);
    af_close(a);
    NEED(af_open(SOUNDS "tone.mod", &a, NULL) == OK);
    af_close(a);

    /* Several XMs can be. */
    NEED(af_open(SOUNDS "tone.xm", &a, NULL) == OK && af_open(SOUNDS "tone.xm", &second, NULL) == OK);
    NEED(af_seek(a, 20000) == OK && af_tell(a) == 20000 && af_tell(second) == 0);
    af_close(second);
    af_close(a);
    af_close(NULL);
    return 0;
}

/* What a file or memory with these bytes gives, both ways. */
static int refused(const void *bytes, size_t size)
{
    AudioFile *a = BAD;

    NEED(af_open_memory(bytes, size, &a, NULL) == ERROR_SOUND_FORMAT && !a);
    NEED(put_file("/tmp/refused.wav", bytes, size) == OK);
    a = BAD;
    NEED(af_open("/tmp/refused.wav", &a, NULL) == ERROR_SOUND_FORMAT && !a);
    return 0;
}

static int errors(void)
{
    AudioFile *a = BAD;
    size_t size;

    NEED(af_open_memory(NULL, 10, &a, NULL) == ERROR_BAD_REQUEST && !a);
    PASS(refused("", 0));
    PASS(refused("abc", 3));
    PASS(refused("RIFF", 4));
    PASS(refused("RIFF\4\0\0\0WAVX", 12));
    PASS(refused("hello, world\n", 13));
    a = BAD;
    NEED(af_open("/rom/sounds/nothing.wav", &a, NULL) == ERROR_FILE_NOT_FOUND && !a);
    a = BAD;
    NEED(af_open("/tmp", &a, NULL) != OK && !a);

    /* One byte too few to have a MOD's 4 letters, and what has them but no more: the reader's own answer. */
    uint8_t *mod = load(SOUNDS "tone.mod", &size);

    NEED(mod);
    PASS(refused(mod, 1083));
    a = BAD;
    NEED(af_open_memory(mod, 1084, &a, NULL) == ERROR_SOUND_FORMAT && !a);
    free(mod);
    return 0;
}

/* The name says nothing. */
static int names(void)
{
    AudioFile *a;
    AudioInfo i;
    size_t size;
    Blob b = ramp(100);

    NEED(put_file("/tmp/wav.mp3", b.p, b.n) == OK);
    NEED(af_open("/tmp/wav.mp3", &a, &i) == OK && i.type == AUDIOFILE_WAV);
    af_close(a);
    free(b.p);

    static const struct {
        const char *from, *to;
        AudioFileType type;
    } wrong[] = { { SOUNDS "tone.mod", "/tmp/mod.wav", AUDIOFILE_MOD },
                  { SOUNDS "tone.xm", "/tmp/xm.mod", AUDIOFILE_XM },
                  { SOUNDS "cbr_info.mp3", "/tmp/mp3.xm", AUDIOFILE_MP3 } };

    for (size_t f = 0; f < sizeof wrong / sizeof *wrong; f++) {
        uint8_t *bytes = load(wrong[f].from, &size);

        NEED(bytes && put_file(wrong[f].to, bytes, size) == OK);
        NEED(af_open(wrong[f].to, &a, &i) == OK && i.type == wrong[f].type);
        af_close(a);
        free(bytes);
    }
    return 0;
}

int main(int argc, char **argv)
{
    switch (argc > 1 ? argv[1][0] : 0) {
    case 'a': return every_file();
    case 'f': return fields();
    case 'p': return passes();
    case 'e': return errors();
    case 'n': return names();
    default: return fail(__LINE__);
    }
}
