/* The whole kernel with a sound file: what is written to /dev/audio/data comes out there, in order and with
 * nothing missing. A busy PC may be late, so there can be silence in the middle. Before that, the
 * instruments of /dev/audio/midi, for the ear: they stay in build/audio-demo.wav. */
#include <stdlib.h>
#include <unistd.h>

#include "devices/sound.h"
#include "driver.h"
#include "kernel.h"
#include "log.h"
#include "part.h"
#include "pc.h"
#include "stream.h"
#include "test.h"

#define COUNT 24000 /* half a second: more than the stream holds */
#define HEADER 44

static int16_t wav[HEADER / 2 + COUNT];
static int16_t found[COUNT * 20];

#define DEMO "build/audio-demo.wav"

static Driver *const drivers[] = { &sound_driver.common, NULL };

/* Never 0, also at the volume of 70. */
static int16_t ramp(int i)
{
    return (int16_t)(i + 100);
}

static void make_wav(void)
{
    static const uint8_t header[] = "RIFF\0\0\0\0WAVEfmt \x10\0\0\0\1\0\1\0\x80\xbb\0\0"
                                    "\0\x77\1\0\2\0\x10\0data\xff\xff\xff\xff";

    memcpy(wav, header, HEADER);
    for (int i = 0; i < COUNT; i++)
        wav[HEADER / 2 + i] = ramp(i);
}

static ValueData value_of(const char *name)
{
    PartValue value;
    ValueData data;

    CHECK(part_value_find(part_find("audio"), name, &value));
    CHECK(part_value_read(&value, &data) == OK);
    return data;
}

static bool is_playing(void)
{
    return value_of("playing").boolean;
}

/* ---- The demo ---- */

#define NOTE_MS 120
#define SEND(...)                                                                             \
    CHECK(stream_write(midi, ((const uint8_t[]){ __VA_ARGS__ }),                              \
                       sizeof((const uint8_t[]){ __VA_ARGS__ }), NULL, SOON_US / 1000) == OK)

static Stream *midi;

static void play_scale(uint8_t instrument)
{
    static const uint8_t keys[] = { 60, 62, 64, 65, 67, 69, 71, 72 };

    SEND(0xc0, instrument);
    for (size_t i = 0; i < sizeof keys; i++) {
        SEND(0x90, keys[i], 100);
        thread_sleep(NOTE_MS);
        SEND(0x80, keys[i], 0);
    }
    thread_sleep(2 * NOTE_MS);
}

static void play_drums(void)
{
    enum { BASS = 36, SNARE = 38, HAT = 42, CRASH = 49 };

    for (int i = 0; i < 16; i++) {
        SEND(0x99, HAT, 80);
        if (i % 4 == 0)
            SEND(0x99, BASS, 110);
        if (i % 4 == 2)
            SEND(0x99, SNARE, 100);
        thread_sleep(NOTE_MS);
        SEND(0x89, HAT, 0, BASS, 0, SNARE, 0);
    }
    SEND(0x99, CRASH, 100);
    thread_sleep(5 * NOTE_MS);
    SEND(0x89, CRASH, 0);
}

static void play_beep(void)
{
    SEND(0xb1, 0, 1, 0xc1, 0, 0x91, 81, 100);
    thread_sleep(500);
}

/* Strings, all double: every voice. */
static void play_chord(void)
{
    SEND(0xc0, 48);
    for (uint8_t i = 0; i < 16; i++)
        SEND(0x90, (uint8_t)(36 + i / 4 * 12 + (const uint8_t[]){ 0, 4, 7, 10 }[i % 4]), 100);
    thread_sleep(1500);
    SEND(0xb0, 123, 0);
}

static void play_demo(void)
{
    /* Piano, organ, flute, trumpet, violin, guitar. */
    static const uint8_t instruments[] = { 0, 19, 73, 56, 40, 24 };

    CHECK(stream_open("/dev/audio/midi", OPEN_WRITE, &midi, 0) == OK);
    for (size_t i = 0; i < sizeof instruments; i++)
        play_scale(instruments[i]);
    play_drums();
    play_beep();
    unsigned before = (unsigned)value_of("limited").unsigned_number;
    play_chord();
    printf("the chord: %u pieces were turned down\n",
           (unsigned)value_of("limited").unsigned_number - before);
    CHECK(stream_close(midi) == OK);
    WAIT_SOON(!is_playing());
    CHECK(!is_playing());
}

/* Each of its first 10 seconds has sound, and what was too loud was turned down, not cut. */
static void check_demo(const char *path)
{
    static int16_t second[48000];
    FILE *file = fopen(path, "rb");
    int seconds = 0;

    CHECK(file && fseek(file, HEADER, SEEK_SET) == 0);
    for (; fread(second, sizeof second, 1, file) == 1 && seconds < 10; seconds++) {
        int loudest = 0, at_top = 0;

        for (int i = 0; i < 48000; i++) {
            loudest = abs(second[i]) > loudest ? abs(second[i]) : loudest;
            at_top += abs(second[i]) >= 32767 * 70 / 100 - 1;
        }
        CHECK(loudest > 500);
        CHECK(at_top < 480); /* 1%: a wave that is cut stays there */
    }
    CHECK(seconds == 10);
    fclose(file);
}

/* ---- Samples ---- */

static void check_file(const char *path)
{
    FILE *file = fopen(path, "rb");
    int next = 0;

    CHECK(file && fseek(file, HEADER, SEEK_SET) == 0);
    size_t count = fread(found, sizeof found[0], sizeof found / sizeof found[0], file);
    fclose(file);
    for (size_t i = 0; i < count && next < COUNT; i++)
        if (found[i] != 0) {
            CHECK(found[i] == ramp(next) * 70 / 100);
            next++;
        }
    CHECK(next == COUNT);
}

void kernel_main(void)
{
    char folder[] = "/tmp/two-of-hearts-audio-XXXXXX", path[64], demo[64];
    Stream *stream;

    CHECK(mkdtemp(folder) != NULL);
    snprintf(path, sizeof path, "%s/sound.wav", folder);
    snprintf(demo, sizeof demo, "%s.%d", DEMO, (int)getpid()); /* several builds may run at once */
    make_wav();
    sound_init(demo);
    log_start();
    kernel_start(drivers);
    play_demo();
    sound_init(path); /* nothing plays now */
    check_demo(demo);
    CHECK(rename(demo, DEMO) == 0);

    CHECK(stream_open("/dev/audio/data", OPEN_WRITE, &stream, 0) == OK);
    CHECK(stream_write(stream, wav, sizeof wav, NULL, SOON_US / 1000) == OK);
    CHECK(stream_close(stream) == OK);
    WAIT_SOON(is_playing());
    WAIT_SOON(!is_playing());
    CHECK(!is_playing());
    drivers_stop();
    check_file(path);

    unlink(path);
    CHECK(rmdir(folder) == 0);
    test_end();
}
