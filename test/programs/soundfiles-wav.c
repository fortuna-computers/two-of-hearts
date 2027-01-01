/* wavfile, by a program that uses soundfiles.1: test/kernel/soundfiles.c starts it. The first argument is a letter
 * that says which test. Returns 0, or the line of the first thing that wasn't as it should, which it also logs.
 * Most of it is from Ace of Clubs' test_wav.c. */
#include <math.h>

#include "soundfiles.h"
#include "soundfiles/wavfile.h"

#define BAD ((WavFile *)8)
#define PATH "/tmp/soundfiles.wav"

static WavFile *open_blob(Blob b, WavInfo *info)
{
    WavFile *w = BAD;

    return wavfile_open_memory(b.p, b.n, &w, info) == OK ? w : NULL;
}

/* All of it, `step` frames at a time: how many frames, or -1 if it didn't end as it should. */
static long read_all(WavFile *w, int16_t *to, int channels, size_t step)
{
    long total = 0;
    size_t got = 0;
    Error e;

    while ((e = wavfile_read(w, to + total * channels, step, &got)) == OK && got)
        total += (long)got;
    return e == ERROR_STREAM_END && !got ? total : -1;
}

static int pcm16(void)
{
    static int16_t in[2000], out[2000];
    const size_t steps[] = { 1000, 1, 7, 5000 };
    WavInfo info;
    size_t got = 9;

    for (int i = 0; i < 2000; i++)
        in[i] = (int16_t)(i * 37 - 30000);
    Blob b = make(pcm(2, 16, 44100), in, sizeof in, sizeof in);
    WavFile *w = open_blob(b, &info);
    NEED(w && info.rate == 44100 && info.channels == 2 && info.frames == 1000 && info.file_bits == 16);
    NEED(!info.file_float && info.file_channels == 2);
    for (int s = 0; s < 4; s++) {
        NEED(wavfile_seek(w, 0) == OK);
        memset(out, 0, sizeof out);
        NEED(read_all(w, out, 2, steps[s]) == 1000 && !memcmp(out, in, sizeof in));
    }
    NEED(wavfile_read(w, out, 10, &got) == ERROR_STREAM_END && got == 0);
    got = 9;
    NEED(wavfile_read(w, out, 0, &got) == OK && got == 0);
    wavfile_close(w);
    free(b.p);
    return 0;
}

/* The first sample of a file with this one frame of one channel. */
static int check_sample(Format f, const void *data, size_t n, int16_t wanted)
{
    Blob b = make(f, data, n, (uint32_t)n);
    WavFile *w = open_blob(b, NULL);
    int16_t out = 0;
    size_t got = 0;

    NEED(w && wavfile_read(w, &out, 1, &got) == OK && got == 1 && out == wanted);
    wavfile_close(w);
    free(b.p);
    return 0;
}

static int formats(void)
{
    const uint8_t bytes[3] = { 0, 128, 255 };
    const float floats[] = { 1.0f, -1.0f, 2.0f, 0.5f, NAN };
    const int16_t wanted[] = { 32767, -32767, 32767, 16383, 0 };
    const int16_t two[2] = { 1234, -5 };
    const float one = 1.0f;
    int16_t out[5];
    size_t got = 0;
    WavInfo info;

    Blob b = make(pcm(1, 8, 8000), bytes, 3, 3);
    WavFile *w = open_blob(b, NULL);
    NEED(w && wavfile_read(w, out, 3, &got) == OK && got == 3);
    NEED(out[0] == -32768 && out[1] == 0 && out[2] == 32512);
    wavfile_close(w);
    free(b.p);

    PASS(check_sample(pcm(1, 24, 22050), "\xff\xff\x7f", 3, 32767));
    PASS(check_sample(pcm(1, 24, 22050), "\x00\x00\x80", 3, -32768));
    PASS(check_sample(pcm(1, 24, 22050), "\x00\x01\x00", 3, 1));
    PASS(check_sample(pcm(1, 32, 48000), "\x00\x00\x34\x12", 4, 0x1234));

    b = make((Format){ 3, 1, 44100, 32, 4, 0 }, floats, sizeof floats, sizeof floats);
    w = open_blob(b, &info);
    NEED(w && info.file_float && info.file_bits == 32);
    NEED(wavfile_read(w, out, 5, &got) == OK && got == 5 && !memcmp(out, wanted, sizeof wanted));
    wavfile_close(w);
    free(b.p);

    b = make((Format){ 1, 2, 44100, 16, 4, 1 }, two, 4, 4);
    w = open_blob(b, &info);
    NEED(w && info.frames == 1 && wavfile_read(w, out, 1, &got) == OK && out[0] == 1234 && out[1] == -5);
    wavfile_close(w);
    free(b.p);
    b = make((Format){ 3, 1, 44100, 32, 4, 1 }, &one, 4, 4);
    w = open_blob(b, &info);
    NEED(w && info.file_float && wavfile_read(w, out, 1, &got) == OK && out[0] == 32767);
    wavfile_close(w);
    free(b.p);
    return 0;
}

static int parts(void)
{
    const int16_t six[12] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 };
    const int16_t three[3] = { 7, 8, 9 }, five[5] = { 1, 2, 3, 4, 5 };
    const uint32_t sizes[] = { UINT32_MAX, 0, 1000 };
    int16_t out[4] = { 0 };
    size_t got = 0;
    WavInfo info;

    /* Only the first two channels of many. */
    Blob b = make(pcm(6, 16, 44100), six, sizeof six, sizeof six);
    WavFile *w = open_blob(b, &info);
    NEED(w && info.channels == 2 && info.file_channels == 6 && info.frames == 2);
    NEED(wavfile_read(w, out, 4, &got) == OK && got == 2);
    NEED(out[0] == 1 && out[1] == 2 && out[2] == 7 && out[3] == 8);
    wavfile_close(w);
    free(b.p);

    /* Parts that aren't known, before and after; odd ones have a byte of filling. */
    b = riff();
    put(&b, "junk", 4);
    put32(&b, 3);
    put(&b, "abc\0", 4);
    put_format(&b, pcm(1, 16, 8000));
    put(&b, "odd ", 4);
    put32(&b, 1);
    put(&b, "x\0", 2);
    put(&b, "data", 4);
    put32(&b, 6);
    put(&b, three, 6);
    put(&b, "LIST", 4);
    put32(&b, 4);
    put(&b, "INFO", 4);
    w = open_blob(b, &info);
    NEED(w && info.frames == 3 && wavfile_read(w, out, 4, &got) == OK && got == 3);
    NEED(out[0] == 7 && out[2] == 9);
    wavfile_close(w);
    free(b.p);

    /* Sizes of "data" that mean "to the end". Half a frame at the end is left out. */
    for (int i = 0; i < 3; i++) {
        b = make(pcm(2, 16, 44100), five, sizeof five, sizes[i]);
        w = open_blob(b, &info);
        NEED(w && info.frames == 2);
        wavfile_close(w);
        free(b.p);
    }
    b = make(pcm(1, 16, 8000), five, sizeof five, 4); /* smaller than the file */
    w = open_blob(b, &info);
    NEED(w && info.frames == 2);
    wavfile_close(w);
    free(b.p);
    return 0;
}

/* Doesn't open, and gives no file. Frees the blob. */
static int refused(Blob b)
{
    WavFile *w = BAD;

    NEED(wavfile_open_memory(b.p, b.n, &w, NULL) == ERROR_SOUND_FORMAT && !w);
    free(b.p);
    return 0;
}

static int refused_format(Format f)
{
    static const uint8_t zeros[8];

    return refused(make(f, zeros, 8, 8));
}

static int errors(void)
{
    static const uint8_t zeros[16];
    Blob b;
    WavFile *w = BAD;

    b = (Blob){ 0 };
    put(&b, "RIFX", 4);
    put32(&b, 0);
    put(&b, "WAVE", 4);
    PASS(refused(b));
    b = (Blob){ 0 };
    put(&b, "RIFF", 4);
    put32(&b, 0);
    put(&b, "AVI ", 4);
    PASS(refused(b));
    PASS(refused(riff())); /* nothing */
    b = riff();            /* no "fmt " */
    put(&b, "data", 4);
    put32(&b, 0);
    PASS(refused(b));
    b = riff(); /* no "data" */
    put_format(&b, pcm(1, 16, 8000));
    PASS(refused(b));
    b = riff(); /* "data" first */
    put(&b, "data", 4);
    put32(&b, 0);
    put_format(&b, pcm(1, 16, 8000));
    PASS(refused(b));
    b = riff(); /* a short "fmt " */
    put(&b, "fmt ", 4);
    put32(&b, 14);
    put(&b, zeros, 14);
    put(&b, "data", 4);
    put32(&b, 0);
    PASS(refused(b));
    b = riff(); /* a "fmt " longer than the file */
    put(&b, "fmt ", 4);
    put32(&b, 100);
    put(&b, zeros, 16);
    PASS(refused(b));
    b = riff(); /* a part that goes far past the end */
    put(&b, "junk", 4);
    put32(&b, UINT32_MAX);
    put_format(&b, pcm(1, 16, 8000));
    PASS(refused(b));

    PASS(refused_format((Format){ 1, 0, 8000, 16, 0, 0 }));  /* no channels */
    PASS(refused_format((Format){ 1, 2, 8000, 16, 3, 0 }));  /* a wrong size of frame */
    PASS(refused_format((Format){ 2, 1, 8000, 16, 2, 0 }));  /* ADPCM */
    PASS(refused_format((Format){ 1, 1, 8000, 12, 2, 0 }));
    PASS(refused_format((Format){ 3, 1, 8000, 64, 8, 0 }));
    PASS(refused_format(pcm(1, 16, 7999)));
    PASS(refused_format(pcm(1, 16, 48001)));
    PASS(refused_format(pcm(1100, 32, 44100))); /* a frame larger than the reader's buffer */
    b = make(pcm(1, 16, 48000), zeros, 8, 8);
    w = open_blob(b, NULL);
    NEED(w);
    wavfile_close(w);

    /* The header cut at every byte: its 44 bytes are all needed. */
    for (size_t n = 0; n <= b.n; n++) {
        w = BAD;
        Error e = wavfile_open_memory(b.p, n, &w, NULL);

        NEED(n < 44 ? e == ERROR_SOUND_FORMAT && !w : e == OK && w);
        if (e == OK)
            wavfile_close(w);
    }
    free(b.p);

    w = BAD;
    NEED(wavfile_open_memory(NULL, 0, &w, NULL) == ERROR_BAD_REQUEST && !w);
    wavfile_close(NULL);
    return 0;
}

static int seek(void)
{
    int16_t in[100], out[10];
    size_t got = 0;

    for (int i = 0; i < 100; i++)
        in[i] = (int16_t)i;
    Blob b = make(pcm(1, 16, 8000), in, sizeof in, sizeof in);
    WavFile *w = open_blob(b, NULL);
    NEED(w && wavfile_tell(w) == 0);
    NEED(wavfile_read(w, out, 10, &got) == OK && got == 10 && wavfile_tell(w) == 10 && out[9] == 9);
    NEED(wavfile_seek(w, 50) == OK && wavfile_tell(w) == 50);
    NEED(wavfile_read(w, out, 1, &got) == OK && out[0] == 50);
    NEED(wavfile_seek(w, 0) == OK && wavfile_read(w, out, 1, &got) == OK && out[0] == 0);
    NEED(wavfile_seek(w, 95) == OK && wavfile_read(w, out, 10, &got) == OK && got == 5 && out[4] == 99);
    NEED(wavfile_seek(w, 5000) == OK && wavfile_tell(w) == 100);
    NEED(wavfile_read(w, out, 1, &got) == ERROR_STREAM_END && got == 0);
    wavfile_close(w);
    free(b.p);
    return 0;
}

enum { FRAMES = 6000 }; /* several pieces of the reader's buffer */

static int files(void)
{
    static int16_t in[FRAMES * 2], out[FRAMES * 2];
    WavFile *w = BAD, *from_memory;
    WavInfo info;
    size_t got = 0;
    Block *cut;

    for (int i = 0; i < FRAMES * 2; i++)
        in[i] = (int16_t)(i * 13);
    Blob b = make(pcm(2, 16, 44100), in, sizeof in, sizeof in);
    NEED(put_file(PATH, b.p, b.n) == OK);

    NEED(wavfile_open("/tmp/nothing.wav", &w, NULL) == ERROR_FILE_NOT_FOUND && !w);
    w = BAD;
    NEED(wavfile_open("/tmp", &w, NULL) != OK && !w);

    NEED(wavfile_open(PATH, &w, &info) == OK && info.frames == FRAMES);
    NEED(read_all(w, out, 2, 777) == FRAMES && !memcmp(out, in, sizeof in));

    /* Two at once, each with its place. */
    from_memory = open_blob(b, NULL);
    NEED(from_memory && wavfile_seek(w, 1500) == OK);
    NEED(wavfile_read(w, out, 2, &got) == OK && got == 2 && !memcmp(out, in + 3000, 8));
    NEED(read_all(from_memory, out, 2, 5000) == FRAMES && !memcmp(out, in, sizeof in));
    NEED(wavfile_read(w, out, 2, &got) == OK && got == 2 && !memcmp(out, in + 3004, 8));
    wavfile_close(from_memory);

    /* Cut short while open: it ends there, in the middle of a frame. */
    NEED(res2h_block_open(PATH, OPEN_WRITE, &cut) == OK);
    NEED(res2h_block_resize(cut, 44 + 4000 * 4 + 2) == OK && res2h_block_close(cut) == OK);
    NEED(wavfile_seek(w, 3000) == OK);
    NEED(wavfile_read(w, out, FRAMES, &got) == OK && got == 1000 && !memcmp(out, in + 6000, 4000));
    NEED(wavfile_tell(w) == 4000);
    NEED(wavfile_read(w, out, FRAMES, &got) == ERROR_STREAM_END && got == 0);
    wavfile_close(w);

    /* And opened like that, only what is there counts. */
    NEED(wavfile_open(PATH, &w, &info) == OK && info.frames == 4000);
    NEED(read_all(w, out, 2, 1000) == 4000 && !memcmp(out, in, 4000 * 4));
    wavfile_close(w);

    Database *folder;
    NEED(res2h_db_open("/tmp", OPEN_WRITE, &folder, NULL, 0) == OK);
    NEED(res2h_db_remove(folder, "soundfiles.wav") == OK && res2h_db_close(folder) == OK);
    free(b.p);
    return 0;
}

int main(int argc, char **argv)
{
    switch (argc > 1 ? argv[1][0] : 0) {
    case 'p': return pcm16();
    case 'f': return formats();
    case 'c': return parts();
    case 'e': return errors();
    case 's': return seek();
    case 'F': return files();
    case 'w': /* stays, so that the test can see which libraries it has */
        LOG("waiting");
        sleep_ms(300);
        return 0;
    default: return fail(__LINE__);
    }
}
