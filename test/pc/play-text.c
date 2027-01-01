/* The part of the program `play` that needs no system: programs/play/text.c. */
#include <string.h>

#include "../../programs/play/play.h"
#include "test.h"

#define RIGHT "\033[C"
#define LEFT "\033[D"

static void check_text(const char *text, const char *wanted)
{
    CHECK(strcmp(text, wanted) == 0);
    if (strcmp(text, wanted) != 0)
        printf("\"%s\", not \"%s\"\n", text, wanted);
}

static void check_time(uint32_t units, uint32_t per_second, const char *wanted)
{
    char text[16];

    write_time(text, sizeof text, units, per_second);
    check_text(text, wanted);
}

static void test_times(void)
{
    check_time(0, 44100, "0:00");
    check_time(4000, 8000, "0:00");
    check_time(59 * 44100, 44100, "0:59");
    check_time(60 * 44100 - 1, 44100, "0:59");
    check_time(60 * 44100, 44100, "1:00");
    check_time(205 * 44100, 44100, "3:25");
    check_time(3599 * 8000, 8000, "59:59");
    check_time(3723 * 8000, 8000, "1:02:03");
    check_time(151999, 1000, "2:31");
    check_time(UINT32_MAX, 1000, "1193:02:47");
    check_time(100, 0, "0:00");
}

static void check_about(AudioInfo info, const char *wanted)
{
    char text[96];

    write_about(text, sizeof text, &info);
    check_text(text, wanted);
}

static AudioInfo wav(uint32_t rate, int bits, int channels, uint32_t seconds)
{
    return (AudioInfo){ .type = AUDIOFILE_WAV, .rate = rate, .channels = channels > 1 ? 2 : 1, .exact = true,
                        .frames = rate * seconds, .file_bits = bits, .file_channels = channels };
}

static AudioInfo module(AudioFileType type, int channels, uint32_t seconds)
{
    return (AudioInfo){ .type = type, .rate = 44100, .channels = 2, .exact = type == AUDIOFILE_MOD,
                        .frames = 44100 * seconds, .module_channels = channels };
}

static void test_samples(void)
{
    AudioInfo with_float = wav(48000, 32, 2, 205);

    with_float.file_float = true;
    check_about(wav(44100, 16, 2, 0), "44100 Hz, 16-bit, stereo, 0:00");
    check_about(wav(8000, 8, 1, 65), "8000 Hz, 8-bit, mono, 1:05");
    check_about(wav(44100, 24, 6, 1), "44100 Hz, 24-bit, 6 channels, 0:01");
    check_about(with_float, "48000 Hz, float, stereo, 3:25");
    check_about((AudioInfo){ .type = AUDIOFILE_MP3, .rate = 44100, .channels = 2, .exact = true,
                             .frames = 44100 * 205, .file_channels = 2, .kbps = 128 },
                "44100 Hz, MP3 128 kbps, stereo, 3:25");
    check_about((AudioInfo){ .type = AUDIOFILE_MP3, .rate = 22050, .channels = 1, .exact = false,
                             .frames = 22050 * 65, .file_channels = 1, .kbps = 64 },
                "22050 Hz, MP3 64 kbps, mono, ~1:05");
    check_about(module(AUDIOFILE_MOD, 4, 151), "MOD, 4 channels, 2:31");
    check_about(module(AUDIOFILE_MOD, 1, 5), "MOD, 1 channel, 0:05");
    check_about(module(AUDIOFILE_XM, 8, 192), "XM, 8 channels, 3:12"); /* not exact, and it isn't said */
}

static void test_notes(void)
{
    char text[64];

    write_about_notes(text, sizeof text, &(MidiFileInfo){ .tracks = 1, .length_ms = 5000 });
    check_text(text, "MIDI, 1 track, 0:05");
    write_about_notes(text, sizeof text, &(MidiFileInfo){ .tracks = 3, .length_ms = 151900 });
    check_text(text, "MIDI, 3 tracks, 2:31");
}

static void test_jumps(void)
{
    CHECK(jump_target(100000, 1, 8000, 1000000) == 140000);
    CHECK(jump_target(100000, -1, 8000, 1000000) == 60000);
    CHECK(jump_target(100000, 3, 8000, 1000000) == 220000);
    CHECK(jump_target(10000, -1, 8000, 1000000) == 0);
    CHECK(jump_target(990000, 1, 8000, 1000000) == 1000000);
    CHECK(jump_target(0, 0, 8000, 0) == 0);
    CHECK(jump_target(UINT32_MAX - 1, 1, 48000, UINT32_MAX) == UINT32_MAX);
}

static Commands read_from(KeyReader *reader, const char *bytes)
{
    Commands commands = { .go = GO_ON };

    read_keys(reader, bytes, strlen(bytes), &commands);
    return commands;
}

static void check_keys(const char *bytes, Go go, bool change_pause, int jumps)
{
    KeyReader reader = { 0 };
    Commands c = read_from(&reader, bytes);

    CHECK(c.go == go && c.change_pause == change_pause && c.jumps == jumps);
    if (c.go != go || c.change_pause != change_pause || c.jumps != jumps)
        printf("with \"%s\": %d %d %d\n", bytes, c.go, c.change_pause, c.jumps);
}

static void test_keys(void)
{
    check_keys("", GO_ON, false, 0);
    check_keys(" ", GO_ON, true, 0);
    check_keys("  ", GO_ON, false, 0);
    check_keys("n", GO_NEXT, false, 0);
    check_keys("q", GO_QUIT, false, 0);
    check_keys("\003", GO_QUIT, false, 0);
    check_keys("z\r\x7f", GO_ON, false, 0);
    check_keys(RIGHT, GO_ON, false, 1);
    check_keys(LEFT, GO_ON, false, -1);
    check_keys("\033[A\033[B", GO_ON, false, 0);
    check_keys("\033x", GO_ON, false, 0);
    check_keys("\033xq", GO_QUIT, false, 0); /* Esc alone takes only the next key */
    check_keys(RIGHT RIGHT, GO_ON, false, 2);
    check_keys(RIGHT RIGHT LEFT, GO_ON, false, 1);
    check_keys(RIGHT " " RIGHT, GO_ON, true, 2);
    CHECK(read_from(&(KeyReader){ 0 }, RIGHT "n").go == GO_NEXT);
    CHECK(read_from(&(KeyReader){ 0 }, "nq").go == GO_QUIT);
    CHECK(read_from(&(KeyReader){ 0 }, "qn").go == GO_QUIT);
}

static void test_cut_arrow(void)
{
    KeyReader reader = { 0 };

    CHECK(read_from(&reader, "\033").jumps == 0);
    CHECK(read_from(&reader, "[").jumps == 0);
    CHECK(read_from(&reader, "C" LEFT "\033[").jumps == 0);
    CHECK(read_from(&reader, "D").jumps == -1);
    CHECK(read_from(&reader, "n").go == GO_NEXT);
}

void kernel_main(void)
{
    test_times();
    test_samples();
    test_notes();
    test_jumps();
    test_keys();
    test_cut_arrow();
    test_end();
}
