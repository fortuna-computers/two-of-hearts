/* /dev/audio/data, from the write to the speaker, with a driver whose pieces end when the test says. */
#include "audio-driver.h"
#include "audio/audio.h"
#include "driver.h"
#include "part.h"
#include "platform_limits.h"
#include "resolver.h"
#include "stream.h"

#define DATA "/dev/audio/data"
#define UNTIL_CLOSE UINT32_MAX
#define MS (RATE / 1000)
#define BUFFER (AUDIO_BUFFER_MS * MS)
#define STACK 8192
#define SILENT_PIECES 400 /* 2 s */

/* ---- Writing ---- */

static void put_number(uint8_t *to, uint32_t number, int size)
{
    for (int i = 0; i < size; i++)
        to[i] = (uint8_t)(number >> 8 * i);
}

static Stream *open_data(void)
{
    Stream *stream;

    CHECK(stream_open(DATA, OPEN_WRITE, &stream, 0) == OK);
    if (!stream)
        test_end();
    return stream;
}

static void write_header(Stream *stream, unsigned rate, unsigned stream_channels, unsigned bits,
                         uint32_t size)
{
    uint8_t header[44] = "RIFF....WAVEfmt \x10\0\0\0\1\0..............data";

    put_number(header + 22, stream_channels, 2);
    put_number(header + 24, rate, 4);
    put_number(header + 34, bits, 2);
    put_number(header + 40, size, 4);
    CHECK(stream_write(stream, header, sizeof header, NULL, 0) == OK);
}

static Stream *open_usual(uint32_t size)
{
    Stream *stream = open_data();

    write_header(stream, RATE, 1, 16, size);
    return stream;
}

#define MEMORY (BUFFER + RATE / 2)
static int16_t *memory; /* what a test writes. The board has no room for static ones */

/* Never 0, and each one is different. */
static int16_t ramp(unsigned i)
{
    return (int16_t)(i + 1);
}

static void make_ramp(void)
{
    memory = mem_alloc(MEMORY * sizeof *memory);
    CHECK(memory);
    if (!memory)
        test_end();
    for (unsigned i = 0; i < MEMORY; i++)
        memory[i] = ramp(i);
}

static Error write_samples(Stream *stream, unsigned from, unsigned count, uint32_t limit_ms)
{
    return stream_write(stream, memory + from, count * sizeof *memory, NULL, limit_ms);
}

/* All of the ramp is heard from `at` on, then 1 ms down to silence. */
static void check_ramp(int line, unsigned at, unsigned from, unsigned count)
{
    bool exact = heard > at + count + MS;

    for (unsigned i = 0; exact && i < count; i++)
        exact = samples[at + i] == ramp(from + i);
    test_check(exact, __FILE__, line, "the ramp is exact");
    for (unsigned i = at + count; exact && i < at + count + MS; i++)
        exact = samples[i] < samples[i - 1] && samples[i] >= 0;
    test_check(exact && is_silent_from(at + count + MS - 1), __FILE__, line, "it fades");
}

/* ---- Without a driver ---- */

/* Half a second more than what fits: it ends, but not before its time. */
static void check_pace(int line)
{
    Stream *stream = open_usual(UNTIL_CLOSE);
    uint64_t start_us = time_now_us();

    test_check(write_samples(stream, 0, MEMORY, SOON_US / 1000) == OK, __FILE__, line,
               "all was written");
    uint32_t ms = (uint32_t)((time_now_us() - start_us) / 1000);
    test_check(ms >= 450, __FILE__, line, "at the right pace");
    CHECK(stream_close(stream) == OK);
}

static void test_no_driver(void)
{
    Stream *stream;

    CHECK(stream_open(DATA, OPEN_READ, &stream, 0) == ERROR_NOT_SUPPORTED);
    CHECK(stream_open(DATA, OPEN_WRITE | OPEN_NEW, &stream, 0) == ERROR_FILE_EXISTS);
    CHECK(stream_open(DATA "/x", OPEN_WRITE, &stream, 0) == ERROR_FILE_NOT_FOLDER);
    CHECK(stream_open("/dev/audio/date", OPEN_WRITE, &stream, 0) == ERROR_FILE_NOT_FOUND);
    CHECK(stream_open("/dev/audio", OPEN_WRITE, &stream, 0) == ERROR_WRONG_TYPE);
    check_pace(__LINE__);
}

/* ---- What is heard ---- */

static void test_exact(void)
{
    Stream *stream = open_usual(UNTIL_CLOSE);

    unsigned before = amplifier_changes;
    listen_again();
    CHECK(write_samples(stream, 0, BUFFER, 0) == OK); /* as much as fits */
    CHECK(stream_flush(stream, NULL) == OK);
    CHECK(stream_close(stream) == OK); /* it doesn't wait */
    unsigned pieces = end_all();
    check_ramp(__LINE__, 0, 0, BUFFER);
    CHECK(amplifier_changes == before + 2 && volume == 70);
    /* Those that the speaker still had at the end didn't end. */
    unsigned expected = (BUFFER + MS) / PIECE + 1 + SILENT_PIECES;
    CHECK(pieces + HELD >= expected && pieces <= expected);
}

/* 100 ms of a sine of 1 kHz with this level, or only in the left channel. */
static void write_sine(Stream *stream, unsigned rate, unsigned stream_channels, unsigned bits,
                       int level)
{
    uint8_t *bytes = mem_alloc(RATE / 10 * 4);
    unsigned size = 0;

    for (unsigned i = 0; i < rate / 10; i++) {
        int sample = (int)(sine(1000.0 * i / rate) * level);

        for (unsigned c = 0; c < stream_channels; c++, sample = 0) {
            put_number(bytes + size, (uint32_t)(bits == 8 ? sample + 128 : sample), (int)bits / 8);
            size += bits / 8;
        }
    }
    CHECK(stream_write(stream, bytes, size, NULL, 0) == OK);
    mem_free(bytes);
}

static void check_sine(int line, unsigned rate, unsigned stream_channels, unsigned bits, int level,
                       double expected)
{
    Stream *stream = open_data();

    write_header(stream, rate, stream_channels, bits, UNTIL_CLOSE);
    listen_again();
    write_sine(stream, rate, stream_channels, bits, level);
    CHECK(stream_close(stream) == OK);
    end_all();
    test_check(near(frequency(4000), 1000, 0.002), __FILE__, line, "the pitch");
    /* The straight line between two samples of 8,000 a second takes away 5%. */
    test_check(near(amount_of(1000, 3840), expected, 0.06), __FILE__, line, "the level");
    test_check(is_silent_from(4800 + 2 * MS), __FILE__, line, "the length");
}

static void test_formats(void)
{
    static const unsigned rates[] = { 8000, 11025, 22050, 44100, 48000 };

    for (int i = 0; i < 5; i++)
        check_sine(__LINE__, rates[i], 1, 16, 20000, 20000);
    check_sine(__LINE__, 44100, 2, 16, 20000, 10000);
    check_sine(__LINE__, 22050, 1, 8, 100, 25600);
    check_sine(__LINE__, 48000, 2, 8, 100, 12800);
}

static void test_wrong(void)
{
    Stream *stream = open_data();
    StreamWait wait = { .stream = stream, .wanted = WAIT_WRITE };
    size_t written;

    CHECK(stream_write(stream, "RIFF....WA", 10, NULL, 0) == OK);
    CHECK(stream_write(stream, "VE", 2, NULL, 0) == OK);
    CHECK(stream_write(stream, "fmt \x10\0\0\0\2\0", 10, &written, 0) == ERROR_SOUND_FORMAT);
    CHECK(stream_write(stream, "\1", 1, &written, 0) == ERROR_SOUND_FORMAT);
    CHECK(stream_wait(&wait, 1, 0) == OK && wait.ready); /* to hear of the error */
    CHECK(stream_close(stream) == OK);
    CHECK(strcmp(error_text(ERROR_SOUND_FORMAT), "this sound format isn't supported") == 0);
}

/* As many as the header says; half a sample counts for nothing. */
static void test_size(void)
{
    Stream *stream = open_usual(1000 * 2 + 1);

    listen_again();
    CHECK(write_samples(stream, 0, MEMORY, 0) == OK); /* it needs no room */
    end_all(); /* it plays, also before the close */
    CHECK(write_samples(stream, 0, 100, 0) == OK);
    CHECK(stream_close(stream) == OK);
    check_ramp(__LINE__, 0, 0, 1000);

    stream = open_usual(UNTIL_CLOSE); /* less than what it needs to start */
    listen_again();
    CHECK(write_samples(stream, 0, 1, 0) == OK && stream_write(stream, "x", 1, NULL, 0) == OK);
    CHECK(stream_close(stream) == OK);
    end_all();
    CHECK(samples[0] == ramp(0) && is_silent_from(1));
}

/* ---- Waiting ---- */

static atomic_bool written;

static void run_writer(void *arg)
{
    CHECK(write_samples(arg, 0, 1, FOREVER) == OK);
    atomic_store(&written, true);
}

static void test_full(void)
{
    Stream *stream = open_usual(UNTIL_CLOSE);
    StreamWait wait = { .stream = stream, .wanted = WAIT_WRITE };
    unsigned count = 0;

    CHECK(stream_wait(&wait, 1, 0) == OK);
    CHECK(write_samples(stream, 0, BUFFER, 0) == OK);
    WAIT_SOON(is_full());
    CHECK(is_full());
    thread_sleep(5); /* it may be about to say that there is room */
    while (count < BUFFER && write_samples(stream, 0, 1, 0) == OK)
        count++;
    /* What the speaker took, and one more, to which the line goes. */
    CHECK(count == HELD * PIECE || count == HELD * PIECE + 1);
    CHECK(write_samples(stream, 0, 1, 10) == ERROR_TIME_LIMIT);
    CHECK(stream_wait(&wait, 1, 0) == ERROR_TIME_LIMIT);

    CHECK(thread_create("writer", run_writer, stream, STACK, PRIORITY_NORMAL));
    thread_sleep(20);
    CHECK(!atomic_load(&written));
    end_pieces(1);
    WAIT_SOON(atomic_load(&written));
    CHECK(atomic_load(&written));
    CHECK(stream_wait(&wait, 1, 0) == OK && wait.ready);
    CHECK(stream_close(stream) == OK);
    end_all();
}

/* It runs dry, and waits for 20 ms before it goes on. */
static void test_dry(void)
{
    const unsigned first = 30 * MS, half = 10 * MS;
    Stream *stream = open_usual(UNTIL_CLOSE);

    listen_again();
    CHECK(write_samples(stream, 0, half, 0) == OK);
    thread_sleep(20);
    CHECK(!is_playing());
    CHECK(write_samples(stream, half, first - half, 0) == OK);
    WAIT_SOON(is_full());
    end_pieces(20);
    check_ramp(__LINE__, 0, 0, first);

    listen_again();
    CHECK(write_samples(stream, first, half, 0) == OK);
    end_pieces(20);
    CHECK(is_silent_from(0));
    CHECK(write_samples(stream, first + half, half, 0) == OK);
    end_pieces(20);
    unsigned at = 0;
    while (at < heard && samples[at] == 0)
        at++;
    check_ramp(__LINE__, at, first, 2 * half);
    CHECK(stream_close(stream) == OK);
    end_all();
}

/* ---- Many ---- */

static unsigned value_of(const char *name)
{
    PartValue value;
    ValueData data;

    CHECK(part_value_find(part_find("audio"), name, &value));
    CHECK(part_value_read(&value, &data) == OK);
    return (unsigned)data.unsigned_number;
}

static void test_most(void)
{
    Stream *streams[AUDIO_SAMPLE_STREAMS], *more;

    for (int i = 0; i < AUDIO_SAMPLE_STREAMS; i++)
        streams[i] = open_usual(UNTIL_CLOSE);
    CHECK(value_of("streams") == AUDIO_SAMPLE_STREAMS);
    CHECK(stream_open(DATA, OPEN_WRITE, &more, 0) == ERROR_TOO_MANY_OPEN && !more);
    CHECK(stream_close(streams[0]) == OK); /* nothing to play */
    streams[0] = open_usual(UNTIL_CLOSE);

    CHECK(write_samples(streams[0], 0, BUFFER, 0) == OK);
    CHECK(stream_close(streams[0]) == OK); /* it plays, so its place isn't free */
    CHECK(value_of("streams") == AUDIO_SAMPLE_STREAMS - 1);
    CHECK(stream_open(DATA, OPEN_WRITE, &more, 0) == ERROR_TOO_MANY_OPEN);
    end_all();
    streams[0] = open_usual(UNTIL_CLOSE);
    for (int i = 0; i < AUDIO_SAMPLE_STREAMS; i++)
        CHECK(stream_close(streams[i]) == OK);
    CHECK(value_of("streams") == 0);
}

/* Two programs with two formats, and then too loud together. */
static void test_together(void)
{
    static uint8_t low[8000 / 10]; /* 8 bits: 0 is the lowest */
    int16_t *high = mem_alloc(RATE / 10 * sizeof *high);
    unsigned before = value_of("limited");
    int32_t both = 0;

    for (int loud = 0; loud < 2; loud++) {
        Stream *a = open_data(), *b = open_data();

        memset(low, loud ? 255 : 128 + 10, sizeof low);
        for (unsigned i = 0; i < RATE / 10; i++)
            high[i] = loud ? 30000 : 1000;
        write_header(a, 8000, 1, 8, UNTIL_CLOSE);
        write_header(b, RATE, 1, 16, UNTIL_CLOSE);
        listen_again();
        CHECK(stream_write(a, low, sizeof low, NULL, 0) == OK);
        CHECK(stream_write(b, high, RATE / 10 * sizeof *high, NULL, 0) == OK);
        CHECK(stream_close(a) == OK && stream_close(b) == OK);
        end_all();
        both = loudest(0, heard);
        CHECK(loud ? both > 32767 - 20 && both <= 32767 : both == 2560 + 1000);
        CHECK(loud ? value_of("limited") > before : value_of("limited") == before);
    }
    mem_free(high);
}

/* ---- The driver leaves ---- */

static void nothing(Device *d) { (void)d; }
static void nothing_removed(Device *d, bool restarting) { (void)d, (void)restarting; }
static void nothing_gap(Device *d, unsigned n) { (void)d, (void)n; }

static SoundEvents borrower = {
    .common = { "sound", nothing, nothing_removed },
    .finished_event = nothing,
    .gap_event = nothing_gap,
    .volume_changed_event = nothing_gap,
};

static void check_plays(int line)
{
    Stream *stream = open_usual(UNTIL_CLOSE);

    listen_again();
    CHECK(write_samples(stream, 0, 1000, 0) == OK && stream_close(stream) == OK);
    end_all();
    check_ramp(line, 0, 0, 1000);
}

static void test_leaves(void)
{
    Stream *stream = open_usual(UNTIL_CLOSE);

    CHECK(write_samples(stream, 0, BUFFER, 0) == OK);
    end_pieces(3);
    unsigned before = volume_changes;
    CHECK(driver_restart(&speaker_driver.common) == OK);
    WAIT_SOON(is_full()); /* it goes on */
    CHECK(is_full() && is_playing() && volume_changes == before + 1);

    devices_borrow(&borrower.common);
    unsigned amplifier = amplifier_changes; /* the pieces stay in the speaker, until audio gets it back */
    check_pace(__LINE__);
    CHECK(amplifier_changes == amplifier);
    CHECK(write_samples(stream, 0, BUFFER, SOON_US / 1000) == OK);
    devices_return(&borrower.common);
    WAIT_SOON(amplifier_changes == amplifier + 2 && is_full());
    CHECK(amplifier_changes == amplifier + 2 && is_full());
    CHECK(stream_close(stream) == OK);
    end_all();
    check_plays(__LINE__);
}

static PartPhase phase(void)
{
    PartStatus status;

    part_status(&speaker_driver.common.part, &status);
    return status.phase;
}

static void test_fails(void)
{
    Stream *stream = open_usual(UNTIL_CLOSE);

    atomic_store(&unanswered, 1); /* the restart helps */
    CHECK(write_samples(stream, 0, BUFFER, 0) == OK);
    WAIT_SOON(is_full());
    CHECK(is_full() && phase() == PART_WORKING);
    CHECK(stream_close(stream) == OK);
    end_all();

    atomic_store(&unanswered, 1000000);
    check_pace(__LINE__);
    WAIT_SOON(phase() == PART_FAILED);
    CHECK(phase() == PART_FAILED);
    check_pace(__LINE__);
    atomic_store(&unanswered, 0);
    CHECK(driver_restart(&speaker_driver.common) == OK);
    WAIT_SOON(is_playing());
    end_all();
    check_plays(__LINE__);
}

/* A driver with another format. */
static void test_two_channels(void)
{
    channels = 2;
    CHECK(driver_restart(&speaker_driver.common) == OK);
    check_plays(__LINE__);
}

/* ---- Threads ---- */

#define WRITERS 4

static atomic_int rounds, writers;

static void run_opener(void *arg)
{
    (void)arg;
    while (atomic_fetch_sub(&rounds, 1) > 0) {
        Stream *stream;
        uint8_t random[2];

        random_bytes(random, sizeof random);
        Error e = stream_open(DATA, OPEN_WRITE, &stream, 0);
        CHECK(e == OK || e == ERROR_TOO_MANY_OPEN);
        if (e != OK) {
            thread_sleep(1);
            continue;
        }
        write_header(stream, 8000 + random[0] * 100, 1 + random[1] % 2, 16, UNTIL_CLOSE);
        CHECK(write_samples(stream, 0, random[1] * 8u, SOON_US / 1000) == OK);
        CHECK(stream_close(stream) == OK);
    }
    atomic_fetch_sub(&writers, 1);
}

static void test_threads(void)
{
    atomic_store(&rounds, 1000);
    atomic_store(&writers, WRITERS);
    for (int i = 0; i < WRITERS; i++)
        CHECK(thread_create("opener", run_opener, NULL, STACK, PRIORITY_NORMAL));
    for (unsigned n = 0; atomic_load(&writers) > 0; n++) {
        if (n % 20 == 0)
            CHECK(driver_restart(&speaker_driver.common) == OK);
        for (int i = 0; i < HELD && try_end_piece(); i++)
            ; /* no more than that: on the board the next one is there at once */
        thread_sleep(1);
    }
    WAIT_SOON(is_playing());
    end_all();
    CHECK(value_of("streams") == 0);
    check_plays(__LINE__);
}

void kernel_main(void)
{
    make_speaker();
    make_ramp();
    resolver_init();
    audio_init();
    test_no_driver();
    drivers_start(speaker_drivers);
    WAIT_SOON(is_playing()); /* the 2 s of silence after the last test */
    end_all();
    test_exact();
    test_formats();
    test_wrong();
    test_size();
    test_full();
    test_dry();
    test_most();
    test_together();
    test_leaves();
    test_fails();
    test_two_channels();
    test_threads();
    CHECK(value_of("busiest_us") > 0);
    test_end();
}
