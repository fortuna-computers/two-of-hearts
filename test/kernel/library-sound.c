/* The sound of base2h, by a program that uses the library: test/programs/library-sound.c. In the emulator a speaker
 * whose pieces end when the test says records what is played; on the Nano, where there is no room for that, it plays
 * in silence, and the test looks at the part audio. What it exports: test/pc/library-names.sh. */
#include "program-tests.h"

#include "part.h"

#ifndef ESP_PLATFORM
#include "audio-driver.h"
#include "driver.h"

#define MS (RATE / 1000)
#endif

static unsigned value_of(const char *name)
{
    PartValue value;
    ValueData data;

    CHECK(part_value_find(part_find("audio"), name, &value));
    CHECK(part_value_read(&value, &data) == OK);
    return strcmp(name, "mute") == 0 ? data.boolean : (unsigned)data.unsigned_number;
}

static void listen_to(void)
{
#ifndef ESP_PLATFORM
    listen_again();
#endif
}

/* Until all that was written has been played. */
static void play_out(void)
{
#ifndef ESP_PLATFORM
    end_all();
#endif
    WAIT_SOON(value_of("streams") == 0 && value_of("notes") == 0);
}

#ifndef ESP_PLATFORM
static double hz(int key)
{
    return 440 * power_of_2((key - 69) / 12.0);
}

/* The 500 Hz tone, this long. */
static void check_tone(int line, unsigned ms)
{
    unsigned end = heard;

    while (end > 0 && samples[end - 1] == 0)
        end--;
    test_check(loudest(0, 50 * MS) > 7000, __FILE__, line, "the level");
    test_check(near(frequency((ms - 10) * MS), 500, 0.01), __FILE__, line, "the pitch");
    test_check(near(end, ms * MS, 0.02), __FILE__, line, "the length");
}
#endif

static void test_formats(void)
{
    for (const char *format = "0\0001\0002\0003\0004\000"; *format; format += 2) {
        listen_to();
        check_works("t", format, NULL);
        play_out();
#ifndef ESP_PLATFORM
        check_tone(__LINE__, 200);
#endif
    }
}

static void test_interrupted(void)
{
    Started s;

    listen_to();
    start_waiting(&s, "i", NULL, NULL);
    thread_sleep(50); /* it waits in the write */
    CHECK(!atomic_load(&s.ended));
    CHECK(process_tell(s.number, "hello") == OK);
    thread_sleep(20);
    play_out();
    wait_end(&s);
    check_worked("i", &s.end);
    wait_programs(0);
#ifndef ESP_PLATFORM
    check_tone(__LINE__, 400);
#endif
}

/* The library's notes sound as the bytes that it must write. */
static void test_notes(void)
{
#ifndef ESP_PLATFORM
    int32_t *first = mem_alloc(SAMPLES_MAX * sizeof *first);

    CHECK(first);
    if (!first)
        test_end();
#endif
    for (const char *which = "0\0001\0002\0003\0004\000"; *which; which += 2) {
        listen_to();
        check_works("n", which, NULL);
        play_out();
#ifndef ESP_PLATFORM
        unsigned count = heard;

        CHECK(count > 50 * MS && loudest(0, count) > 0);
        memcpy(first, samples, count * sizeof *first);
        listen_to();
        check_works("r", which, NULL);
        play_out();
        CHECK(heard == count && memcmp(first, samples, count * sizeof *first) == 0);
#endif
    }
}

static void test_beep(void)
{
    listen_to();
    check_works("b", NULL, NULL);
    play_out();
#ifndef ESP_PLATFORM
    CHECK(loudest(0, 50 * MS) > WAVE_LOUDEST / 4);
    CHECK(near(frequency(50 * MS), hz(81), 0.01));
    CHECK(is_silent_from(400 * MS));
#endif
}

static void test_volume(void)
{
    unsigned volume = value_of("volume");
    char was[3] = { (char)('0' + volume / 10 % 10), (char)('0' + volume % 10), 0 };

    CHECK(volume < 100 && !value_of("mute"));
    check_works("v", NULL, NULL);
    CHECK(value_of("volume") == 30 && value_of("mute"));
    check_works("V", was, NULL);
    CHECK(value_of("volume") == volume && !value_of("mute"));
}

void kernel_main(void)
{
#ifndef ESP_PLATFORM
    make_speaker();
#endif
    program_tests_init("library-sound");
#ifndef ESP_PLATFORM
    drivers_start(speaker_drivers);
#endif

    check_works("w", NULL, NULL); /* nothing is heard, so there is no piece to wait for */
    WAIT_SOON(value_of("streams") == 0 && value_of("notes") == 0);
    check_works("x", NULL, NULL);
    play_out();
    test_formats();
    test_interrupted();
    test_notes();
    test_beep();
    test_volume();
    test_end();
}
