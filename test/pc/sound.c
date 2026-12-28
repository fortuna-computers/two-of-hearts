/* The emulator's sound, through sound.h, and the WAV file with what was played. The test's
 * thread is the module's. Times have wide margins: a busy PC may be late, never early. */
#include "devices/sound.h"

#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "pc.h"
#include "test.h"
#include "tone.h"

#define SAMPLES 240 /* in a piece */
#define HELD 6
#define PIECES 100

static Device *current;
static Thread *tester;
static atomic_int finished, gaps;
static atomic_int gaps_at_last; /* when piece number PIECES ended */

static char folder[] = "/tmp/two-of-hearts-sound-XXXXXX";
static char path[64];
static int16_t pieces[PIECES][SAMPLES];

static void added_event(Device *d)
{
    current = d;
}

static void removed_event(Device *d, bool restarting)
{
    (void)restarting;
    CHECK(d == current);
    current = NULL;
}

static void finished_event(Device *d)
{
    (void)d;
    if (atomic_fetch_add(&finished, 1) + 1 == PIECES)
        atomic_store(&gaps_at_last, atomic_load(&gaps));
    thread_wake(tester);
}

static void gap_event(Device *d, unsigned samples)
{
    (void)d;
    CHECK(samples == SAMPLES);
    atomic_fetch_add(&gaps, 1);
}

static void volume_changed_event(Device *d, unsigned volume)
{
    (void)d;
    (void)volume;
    CHECK(false);
}

static SoundEvents events = {
    .common = { DEVICE_SOUND, added_event, removed_event },
    .finished_event = finished_event,
    .gap_event = gap_event,
    .volume_changed_event = volume_changed_event,
};

/* ---- The file ---- */

typedef struct {
    size_t count;     /* of samples, by the header */
    size_t size;      /* of the file */
    int16_t *samples; /* free it */
} Wav;

static uint32_t number_at(const uint8_t *bytes, size_t at)
{
    uint32_t n;

    memcpy(&n, bytes + at, sizeof n);
    return n;
}

/* The header's sizes may be behind only while something plays. */
static Wav read_wav(void)
{
    static const uint8_t format[] = "WAVEfmt \x10\0\0\0\1\0\1\0\x80\xbb\0\0\0\x77\1\0\2\0\x10\0data";
    uint8_t header[44] = { 0 };
    struct stat s = { 0 };
    FILE *file = fopen(path, "rb");
    Wav wav = { 0 };

    CHECK(file && fread(header, 1, sizeof header, file) == sizeof header);
    CHECK(memcmp(header, "RIFF", 4) == 0 && memcmp(header + 8, format, sizeof format - 1) == 0);
    CHECK(number_at(header, 4) == number_at(header, 40) + 36);
    CHECK(fstat(fileno(file), &s) == 0);
    wav.size = (size_t)s.st_size;
    wav.count = number_at(header, 40) / sizeof(int16_t);
    CHECK(sizeof header + wav.count * sizeof(int16_t) <= wav.size);
    wav.samples = malloc(wav.count * sizeof(int16_t) + 1);
    CHECK(fread(wav.samples, sizeof(int16_t), wav.count, file) == wav.count);
    fclose(file);
    return wav;
}

/* When nothing plays, all of the file is in its header. */
static size_t count_samples(void)
{
    Wav wav = read_wav();

    CHECK(wav.size == 44 + wav.count * sizeof(int16_t));
    free(wav.samples);
    return wav.count;
}

static bool is_silent(const int16_t *samples, size_t count)
{
    for (size_t i = 0; i < count; i++)
        if (samples[i] != 0)
            return false;
    return true;
}

/* ---- Playing ---- */

static void begin(void)
{
    atomic_store(&finished, 0);
    atomic_store(&gaps, 0);
    CHECK(sound_set_playing(current, true) == OK);
}

static void wait_finished(int count)
{
    while (atomic_load(&finished) < count)
        thread_sleep(FOREVER);
}

/* Plays one piece alone and gives what the file has of it. */
static void play_one(const int16_t *piece, int16_t *out)
{
    size_t before = count_samples();

    begin();
    CHECK(sound_play(current, piece) == OK);
    wait_finished(1);
    CHECK(sound_set_playing(current, false) == OK);
    Wav wav = read_wav();
    CHECK(wav.count >= before + SAMPLES);
    memcpy(out, wav.samples + before, SAMPLES * sizeof *out);
    free(wav.samples);
}

static void test_describe(void)
{
    SoundInfo info;

    CHECK(strcmp(current->name, "PC sound") == 0);
    CHECK(sound_describe(current, &info) == OK);
    CHECK(info.rate == 48000 && info.channels == 1 && info.piece_samples == SAMPLES &&
          info.pieces == HELD);
}

/* False if this PC was too busy to deliver in time: the pieces then have gaps between them. */
static bool play_many(void)
{
    size_t before = count_samples();
    int delivered = 0;

    begin();
    uint64_t start_us = time_now_us();
    while (atomic_load(&finished) < PIECES) {
        while (delivered < PIECES && delivered - atomic_load(&finished) < HELD)
            CHECK(sound_play(current, pieces[delivered++]) == OK);
        thread_sleep(FOREVER);
    }
    CHECK(time_now_us() - start_us >= 495000);
    CHECK(sound_set_playing(current, false) == OK);
    CHECK(atomic_load(&finished) == PIECES);
    if (atomic_load(&gaps_at_last) > 0)
        return false;

    Wav wav = read_wav();
    size_t rest = before + PIECES * SAMPLES;
    CHECK(wav.count >= rest && wav.count == rest + (size_t)atomic_load(&gaps) * SAMPLES);
    CHECK(memcmp(wav.samples + before, pieces, sizeof pieces) == 0);
    CHECK(is_silent(wav.samples + rest, wav.count - rest));
    free(wav.samples);
    return true;
}

static void test_many(void)
{
    int tries = 1;

    while (!play_many() && tries < 5)
        tries++;
    CHECK(tries < 5);
}

static void test_refused(void)
{
    CHECK(sound_play(current, pieces[0]) == ERROR_BAD_REQUEST);
    CHECK(sound_set_playing(current, false) == OK);
    begin();
    CHECK(sound_set_playing(current, true) == OK);

    /* A busy PC may end one in between, and then there is room for another. */
    int accepted = 0;
    while (sound_play(current, pieces[accepted]) == OK)
        accepted++;
    CHECK(accepted >= HELD && accepted <= HELD + atomic_load(&finished));
    CHECK(sound_set_playing(current, false) == OK);
    CHECK(atomic_load(&finished) == accepted);
    CHECK(sound_play(current, pieces[0]) == ERROR_BAD_REQUEST);
}

static void test_stop(void)
{
    begin();
    for (int i = 0; i < HELD; i++)
        CHECK(sound_play(current, pieces[i]) == OK);
    CHECK(sound_set_playing(current, false) == OK);
    CHECK(atomic_load(&finished) == HELD);
    int gaps_before = atomic_load(&gaps);
    size_t before = count_samples();
    thread_sleep(30);
    CHECK(sound_set_playing(current, false) == OK);
    CHECK(atomic_load(&finished) == HELD && atomic_load(&gaps) == gaps_before);
    CHECK(count_samples() == before);

    int16_t found[SAMPLES];
    play_one(pieces[7], found);
    CHECK(memcmp(found, pieces[7], sizeof found) == 0);
}

static void test_gap(void)
{
    size_t before = count_samples();

    begin();
    CHECK(sound_play(current, pieces[1]) == OK);
    wait_finished(1);
    uint64_t end_us = time_now_us() + 50000;
    while (time_now_us() < end_us)
        thread_sleep(10);
    CHECK(atomic_load(&gaps) > 0);
    CHECK(sound_play(current, pieces[2]) == OK);
    wait_finished(2);
    CHECK(sound_set_playing(current, false) == OK);

    Wav wav = read_wav();
    const int16_t *at = wav.samples + before, *end = wav.samples + wav.count;
    CHECK(end - at == (2 + atomic_load(&gaps)) * SAMPLES);
    CHECK(memcmp(at, pieces[1], sizeof pieces[1]) == 0);
    at += SAMPLES;
    while (at < end && is_silent(at, SAMPLES))
        at += SAMPLES;
    CHECK(at < end && memcmp(at, pieces[2], sizeof pieces[2]) == 0);
    at += SAMPLES;
    CHECK(is_silent(at, (size_t)(end - at)));
    free(wav.samples);
}

static void test_volume(void)
{
    static int16_t piece[SAMPLES] = { -32768, 32767, 101, -101, 1 };
    int16_t found[SAMPLES];

    play_one(piece, found);
    CHECK(memcmp(found, piece, sizeof piece) == 0);
    CHECK(sound_set_volume(current, 50) == OK);
    play_one(piece, found);
    CHECK(found[0] == -16384 && found[1] == 16383 && found[2] == 50 && found[3] == -50 &&
          found[4] == 0);
    CHECK(sound_set_volume(current, 101) == ERROR_BAD_REQUEST);
    play_one(piece, found);
    CHECK(found[0] == -16384);
    CHECK(sound_set_volume(current, 0) == OK);
    play_one(piece, found);
    CHECK(is_silent(found, SAMPLES));
    CHECK(sound_set_volume(current, 100) == OK);
}

/* What kill -9 would leave: the header is at most a second behind. */
static void test_header_while_playing(void)
{
    size_t before = count_samples();

    begin();
    CHECK(sound_play(current, pieces[0]) == OK);
    uint64_t end_us = time_now_us() + 5000000;
    while (atomic_load(&gaps) < 210 && time_now_us() < end_us)
        thread_sleep(20);
    Wav wav = read_wav();
    CHECK(wav.count >= before + 48000);
    free(wav.samples);
    CHECK(sound_set_playing(current, false) == OK);
}

static PartValue value_of(const char *name)
{
    PartValue value = { 0 };

    CHECK(part_value_find(&sound_driver.common.part, name, &value));
    return value;
}

static uint64_t read_value(const char *name)
{
    PartValue value = value_of(name);
    ValueData data = { 0 };

    CHECK(part_value_read(&value, &data) == OK);
    return data.type == VALUE_BOOL ? data.boolean : data.unsigned_number;
}

static Error change_volume(unsigned volume)
{
    PartValue value = value_of("volume");

    return part_value_change(&value, &(ValueData){ .type = VALUE_UNSIGNED,
                                                   .unsigned_number = volume });
}

static void test_values(void)
{
    static int16_t piece[SAMPLES] = { 1000, -1000 };
    int16_t found[SAMPLES];

    CHECK(read_value("volume") == 100 && !read_value("playing"));
    CHECK(change_volume(50) == OK && read_value("volume") == 50);
    play_one(piece, found);
    CHECK(found[0] == 500 && found[1] == -500);
    CHECK(change_volume(101) == ERROR_BAD_REQUEST && read_value("volume") == 50);
    CHECK(sound_set_volume(current, 100) == OK && read_value("volume") == 100);

    uint64_t gaps_before = read_value("gaps");
    begin();
    CHECK(read_value("playing"));
    CHECK(sound_play(current, pieces[0]) == OK);
    uint64_t end_us = time_now_us() + 5000000;
    while (atomic_load(&gaps) < 3 && time_now_us() < end_us)
        thread_sleep(10);
    CHECK(sound_set_playing(current, false) == OK);
    CHECK(atomic_load(&gaps) >= 3);
    CHECK(read_value("gaps") == gaps_before + (uint64_t)atomic_load(&gaps));

    CHECK(change_volume(50) == OK && driver_restart(&sound_driver.common) == OK);
    CHECK(read_value("volume") == 100 && read_value("gaps") == 0);
}

static Error run_tone(char *answer, size_t size)
{
    Part *part = &sound_driver.common.part;
    const Action *tone = part_action_find(part, "tone");

    CHECK(tone != NULL);
    return part_action_run(part, tone, NULL, 0, answer, size);
}

static void test_tone(void)
{
    int16_t turn[48];
    char answer[64];
    size_t before = count_samples();
    int finished_before = atomic_load(&finished), gaps_before = atomic_load(&gaps);

    CHECK(sound_set_volume(current, 50) == OK);
    uint64_t start_us = time_now_us();
    CHECK(run_tone(answer, sizeof answer) == OK);
    CHECK(time_now_us() - start_us >= 495000);
    CHECK(sound_set_volume(current, 100) == OK);
    CHECK(atomic_load(&finished) == finished_before && atomic_load(&gaps) == gaps_before);

    Wav wav = read_wav();
    CHECK(wav.count == before + 24000);
    tone_fill(turn, 48);
    CHECK(turn[12] == 8192 && turn[24] == 0 && turn[36] == -8192);
    int wrong = 0;
    for (size_t i = before; i < wav.count; i++)
        wrong += wav.samples[i] != turn[(i - before) % 48] / 2;
    CHECK(wrong == 0);
    free(wav.samples);

    begin();
    CHECK(run_tone(answer, sizeof answer) == ERROR_BAD_REQUEST);
    CHECK(strcmp(answer, "something is playing") == 0);
    CHECK(sound_set_playing(current, false) == OK);
    CHECK(count_samples() == before + 24000);
}

static void test_restart(void)
{
    static int16_t loud[SAMPLES] = { 32767, -32768 };
    int16_t found[SAMPLES];

    CHECK(sound_set_volume(current, 50) == OK);
    begin();
    for (int i = 0; i < 3; i++)
        CHECK(sound_play(current, pieces[i]) == OK);
    CHECK(driver_restart(&sound_driver.common) == OK && current);
    int finished_before = atomic_load(&finished);
    CHECK(sound_play(current, pieces[0]) == ERROR_BAD_REQUEST);
    thread_sleep(30);
    CHECK(atomic_load(&finished) == finished_before);
    CHECK(count_samples() > 0);
    play_one(loud, found);
    CHECK(memcmp(found, loud, sizeof loud) == 0);
}

void kernel_main(void)
{
    tester = thread_self();
    for (int i = 0; i < PIECES; i++)
        for (int j = 0; j < SAMPLES; j++)
            pieces[i][j] = (int16_t)(i * SAMPLES + j + 1); /* never silent */
    CHECK(mkdtemp(folder) != NULL);
    snprintf(path, sizeof path, "%s/sound.wav", folder);

    events_register(&events.common);
    sound_init(path);
    drivers_start(platform_drivers);
    test_describe();
    CHECK(count_samples() == 0);
    test_many();
    test_refused();
    test_stop();
    test_gap();
    test_volume();
    test_header_while_playing();
    test_values();
    test_tone();
    test_restart();
    drivers_stop();
    CHECK(!current);

    unlink(path);
    CHECK(rmdir(folder) == 0);
    test_end();
}
