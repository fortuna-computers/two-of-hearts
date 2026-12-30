/* The sound of programs: beep() of library/, and a program's own instrument, from a program to the speaker,
 * with a driver whose pieces end when the test says. */
#include "audio-driver.h"
#include "driver.h"
#include "part.h"
#include "platform_limits.h"
#include "program-tests.h"
#include "stream.h"

#define MS (RATE / 1000)

static double hz(int key)
{
    return 440 * power_of_2((key - 69) / 12.0);
}

static unsigned value_of(const char *name)
{
    PartValue value;
    ValueData data;

    CHECK(part_value_find(part_find("audio"), name, &value));
    CHECK(part_value_read(&value, &data) == OK);
    return (unsigned)data.unsigned_number;
}

static Stream *open_midi(void)
{
    Stream *stream = NULL;

    /* The place of one that was closed is free only after the next piece. */
    for (int i = 0; i < 1000 && stream_open("/dev/audio/midi", OPEN_WRITE, &stream, 0) == ERROR_TOO_MANY_OPEN;
         i++) {
        try_end_piece();
        thread_sleep(1);
    }
    CHECK(stream);
    if (!stream)
        test_end();
    return stream;
}

static void run(const char *letter)
{
    check_works(letter, NULL, NULL);
}

/* What was heard since listen_again is the beep, and it ended by itself. */
static void check_beep(int line)
{
    test_check(loudest(0, 50 * MS) > WAVE_LOUDEST / 4, __FILE__, line, "the level");
    test_check(near(frequency(50 * MS), hz(81), 0.01), __FILE__, line, "the pitch");
    test_check(is_silent_from(400 * MS), __FILE__, line, "the end");
}

static void test_beep(void)
{
    listen_again();
    run("b"); /* it has ended before the first piece does */
    end_all();
    check_beep(__LINE__);
}

static void test_twice(void)
{
    listen_again();
    run("b");
    run("b");
    WAIT_SOON(is_full());
    end_pieces(2);
    CHECK(value_of("notes") == 2);
    end_all();
    CHECK(is_silent_from(400 * MS));
}

static void test_full(void)
{
    Stream *streams[AUDIO_MIDI_STREAMS];

    for (int i = 0; i < AUDIO_MIDI_STREAMS; i++)
        streams[i] = open_midi();
    run("f");
    /* A note, so that pieces end: after the next one the place of a closed stream is free. */
    CHECK(stream_write(streams[1], "\x90\x45\x7f", 3, NULL, 0) == OK);
    WAIT_SOON(is_full());
    CHECK(stream_close(streams[0]) == OK);
    end_pieces(2);
    run("b");
    for (int i = 1; i < AUDIO_MIDI_STREAMS; i++)
        CHECK(stream_close(streams[i]) == OK);
    end_all();
}

/* From when all the pieces in the speaker are new. */
static void hear_pieces(unsigned count)
{
    WAIT_SOON(is_full());
    end_pieces(HELD + 1);
    listen_again();
    end_pieces(count);
}

static void test_instrument(void)
{
    Started s;

    start_waiting(&s, "i", NULL, NULL);
    hear_pieces(20);
    CHECK(near(frequency(heard), 440, 0.002));
    /* A pure sine, at the channel's first volume, 100 of 127: 4.15 dB less than the loudest. */
    CHECK(near(loudest(0, heard), WAVE_LOUDEST * from_db(-4.15), 0.02));
    CHECK(near(amount_of(440, heard), loudest(0, heard), 0.02));
    wait_end(&s);
    wait_programs(0);
    listen_again();
    end_all();
    CHECK(is_silent_from((HELD + 1) * PIECE));

    /* Another stream that chooses 5 meanwhile has MIDI's. Heard once the program's note is gone. */
    start_waiting(&s, "i", NULL, NULL);
    Stream *other = open_midi();
    CHECK(stream_write(other, "\xc0\x05\x90\x45\x7f", 5, NULL, 0) == OK);
    WAIT_SOON(is_full());
    end_pieces(2);
    CHECK(value_of("notes") == 2);
    wait_end(&s);
    wait_programs(0);
    hear_pieces(20);
    CHECK(loudest(0, heard) > WAVE_LOUDEST / 20);
    CHECK(amount_of(440, heard) < 0.9 * loudest(0, heard)); /* not a pure sine */
    CHECK(stream_close(other) == OK);
    end_all();
}

void kernel_main(void)
{
    make_speaker();
    program_tests_init("use-sound");

    run("b"); /* without a driver: it plays in silence */
    WAIT_SOON(value_of("notes") == 0);
    drivers_start(speaker_drivers);

    test_beep();
    test_twice();
    test_full();
    test_instrument();

    /* No stream stayed open. */
    Stream *streams[AUDIO_MIDI_STREAMS];
    for (int i = 0; i < AUDIO_MIDI_STREAMS; i++)
        streams[i] = open_midi();
    for (int i = 0; i < AUDIO_MIDI_STREAMS; i++)
        CHECK(stream_close(streams[i]) == OK);
    test_end();
}
