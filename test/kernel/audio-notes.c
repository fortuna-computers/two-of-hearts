/* /dev/audio/midi, from the write to the speaker, with a driver whose pieces end when the test says. */
#include "audio-driver.h"
#include "audio/audio.h"
#include "audio/midi.h"
#include "driver.h"
#include "part.h"
#include "platform_limits.h"
#include "resolver.h"
#include "stream.h"

#define MIDI "/dev/audio/midi"
#define MS (RATE / 1000)
#define STACK 8192
#define SILENT_PIECES 400 /* 2 s */

/* ---- Writing ---- */

static Stream *open_midi(void)
{
    Stream *stream = NULL;

    /* The place of one that was closed is free only after the next piece. */
    for (int i = 0; i < 1000 && stream_open(MIDI, OPEN_WRITE, &stream, 0) == ERROR_TOO_MANY_OPEN; i++) {
        try_end_piece();
        thread_sleep(1);
    }
    CHECK(stream);
    if (!stream)
        test_end();
    return stream;
}

static void send(Stream *to, const uint8_t *bytes, size_t size)
{
    CHECK(stream_write(to, bytes, size, NULL, 0) == OK);
}

#define SEND(to, ...) send(to, (const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ }))

static void hand_over(Stream *to, uint8_t number, Instrument instrument)
{
    uint8_t message[MIDI_INSTRUMENT_SIZE];

    instrument_to_midi(MIDI_INSTRUMENT, number, &instrument, message);
    send(to, message, sizeof message);
}

/* Its instrument 0 is this one, and channel 1 is at its loudest. */
static Stream *open_with(Instrument instrument)
{
    Stream *stream = open_midi();

    hand_over(stream, 0, instrument);
    SEND(stream, 0xb0, 7, 127);
    return stream;
}

/* A pure sine that takes about 0.3 s to fade after it was let go. */
static Instrument slow(void)
{
    Instrument i = pure();

    i.half[0].sustain_release[1] = 0x07;
    return i;
}

static unsigned value_of(const char *name)
{
    PartValue value;
    ValueData data;

    CHECK(part_value_find(part_find("audio"), name, &value));
    CHECK(part_value_read(&value, &data) == OK);
    return data.type == VALUE_BOOL ? data.boolean : (unsigned)data.unsigned_number;
}

static double hz(int key)
{
    return 440 * power_of_2((key - 69) / 12.0);
}

/* What was heard since listen_again is a sine at the loudest with this key. */
static void check_sine(int line, int key)
{
    test_check(near(frequency(heard), hz(key), 0.002), __FILE__, line, "the pitch");
    test_check(near(loudest(0, heard), WAVE_LOUDEST, 0.01), __FILE__, line, "the level");
}

/* From when all the pieces in the speaker are new, and one more: what was let go is gone after 3 ms. */
static void hear_pieces(unsigned count)
{
    WAIT_SOON(is_full());
    end_pieces(HELD + 1);
    listen_again();
    end_pieces(count);
}

/* ---- Without a driver ---- */

static Error act(const char *name, unsigned count, const char *a, const char *b, const char *c)
{
    const char *const arguments[] = { a, b, c };
    char answer[200];
    Part *part = part_find("audio");

    return part_action_run(part, part_action_find(part, name), arguments, count, answer, sizeof answer);
}

static void test_no_driver(void)
{
    Stream *stream;

    CHECK(stream_open(MIDI, OPEN_READ, &stream, 0) == ERROR_NOT_SUPPORTED);
    CHECK(stream_open(MIDI, OPEN_WRITE | OPEN_NEW, &stream, 0) == ERROR_FILE_EXISTS);
    CHECK(stream_open(MIDI "/x", OPEN_WRITE, &stream, 0) == ERROR_FILE_NOT_FOLDER);
    CHECK(stream_open("/dev/audio/mid", OPEN_WRITE, &stream, 0) == ERROR_FILE_NOT_FOUND);

    /* The action comes first of all, also before any open. */
    CHECK(act("note", 3, "128", "80", "10") == OK);
    WAIT_SOON(value_of("notes") == 1);
    CHECK(value_of("notes") == 1);
    WAIT_SOON(!value_of("playing"));
    CHECK(value_of("notes") == 0);
}

/* ---- What is heard ---- */

static void test_note(void)
{
    Stream *stream = open_with(pure());
    unsigned before = amplifier_changes;

    listen_again();
    SEND(stream, 0xc0, 0); /* no note: the speaker stays off */
    thread_sleep(20);
    CHECK(amplifier_changes == before && !value_of("playing"));

    SEND(stream, 0x90, 69, 127);
    WAIT_SOON(is_full());
    end_pieces(20);
    check_sine(__LINE__, 69);
    CHECK(loudest(0, PIECE) > WAVE_LOUDEST / 2); /* from the first piece on */
    CHECK(value_of("notes") == 1 && value_of("playing"));

    end_pieces(SILENT_PIECES + 10); /* it isn't silence */
    CHECK(is_playing());
    listen_again();
    SEND(stream, 0x80, 69, 0);
    unsigned pieces = end_all();
    CHECK(is_silent_from((HELD + 1) * PIECE));
    CHECK(pieces >= SILENT_PIECES && pieces <= SILENT_PIECES + HELD + 1);
    CHECK(value_of("notes") == 0 && amplifier_changes == before + 2);
    CHECK(stream_close(stream) == OK);
}

/* The same channel, number and key: each has its own instrument, and lets go only its own. */
static void test_two(void)
{
    Stream *a = open_with(pure_at(69)), *b = open_with(pure_at(81)), *c = open_midi();

    SEND(a, 0x90, 60, 127);
    SEND(b, 0x90, 60, 127);
    hear_pieces(20);
    CHECK(near(amount_of(hz(69), heard), WAVE_LOUDEST, 0.03));
    CHECK(near(amount_of(hz(81), heard), WAVE_LOUDEST, 0.03));
    SEND(a, 0x80, 60, 0);
    hear_pieces(20);
    check_sine(__LINE__, 81);
    SEND(b, 0xb0, 120, 0);
    SEND(c, 0x90, 60, 127); /* a piano, also with this number */
    hear_pieces(20);
    CHECK(loudest(0, heard) > 0);
    CHECK(amount_of(hz(69), heard) < WAVE_LOUDEST / 20 && amount_of(hz(81), heard) < WAVE_LOUDEST / 4);
    CHECK(stream_close(a) == OK && stream_close(b) == OK && stream_close(c) == OK);
    end_all();
}

static void test_cut(void)
{
    Stream *stream = open_with(pure());

    SEND(stream, 0x90, 57, 127); /* so that the pieces go on between the two */
    hear_pieces(1);
    SEND(stream, 0x80, 57);
    hear_pieces(2);
    CHECK(value_of("notes") == 1);
    SEND(stream, 0, 0x90, 81);
    hear_pieces(2);
    CHECK(value_of("notes") == 0);
    SEND(stream, 127);
    hear_pieces(20);
    check_sine(__LINE__, 81);
    CHECK(stream_close(stream) == OK);
    end_all();
}

static void test_with_samples(void)
{
    uint8_t wav[] = "RIFF\0\0\0\0WAVEfmt \x10\0\0\0\1\0\1\0\x80\xbb\0\0\0\x77\1\0\2\0\x10\0data\xff\xff\xff\xff";
    int16_t *level = mem_alloc(RATE / 10 * sizeof *level);
    Stream *notes = open_with(pure()), *data;

    CHECK(level);
    if (!level)
        test_end();
    for (int i = 0; i < RATE / 10; i++)
        level[i] = 1000;
    CHECK(stream_open("/dev/audio/data", OPEN_WRITE, &data, 0) == OK);
    CHECK(stream_write(data, wav, sizeof wav - 1, NULL, 0) == OK);
    CHECK(stream_write(data, level, RATE / 10 * sizeof *level, NULL, 0) == OK);
    SEND(notes, 0x90, 69, 127);
    hear_pieces(8);
    CHECK(near(loudest(0, heard), WAVE_LOUDEST + 1000, 0.01));
    CHECK(near(amount_of(440, 1200 /* 11 periods */), WAVE_LOUDEST, 0.03));
    CHECK(stream_close(data) == OK && stream_close(notes) == OK);
    mem_free(level);
    end_all();
}

/* ---- A full queue ---- */

static atomic_bool written;
#define SET 80 /* instruments */
static uint8_t *set; /* SET messages: more than the queue holds */

static void run_writer(void *arg)
{
    CHECK(stream_write(arg, set, SET * MIDI_INSTRUMENT_SIZE, NULL, FOREVER) == OK);
    atomic_store(&written, true);
}

static void test_full(void)
{
    static const uint8_t nothing[AUDIO_MIDI_QUEUE_SIZE] = { 0 }; /* without a first byte: skipped */
    Stream *stream = open_with(pure());
    StreamWait wait = { .stream = stream, .wanted = WAIT_WRITE };

    SEND(stream, 0x90, 69, 127);
    hear_pieces(1);
    SEND(stream, 0xf7);
    send(stream, nothing, sizeof nothing - 1);
    CHECK(stream_write(stream, nothing, 1, NULL, 10) == ERROR_TIME_LIMIT);
    CHECK(stream_wait(&wait, 1, 0) == ERROR_TIME_LIMIT);

    set = mem_alloc(SET * MIDI_INSTRUMENT_SIZE);
    CHECK(set);
    if (!set)
        test_end();
    for (int i = 0; i < SET; i++) {
        const Instrument instrument = pure_at(40 + i);
        instrument_to_midi(MIDI_INSTRUMENT, (uint8_t)i, &instrument, set + i * MIDI_INSTRUMENT_SIZE);
    }
    CHECK(thread_create("writer", run_writer, stream, STACK, PRIORITY_NORMAL));
    thread_sleep(20);
    CHECK(!atomic_load(&written));
    unsigned pieces = 0;
    for (; !atomic_load(&written) && pieces < 1000; pieces++) {
        end_pieces(1);
        thread_sleep(1);
    }
    CHECK(atomic_load(&written) && pieces >= 4); /* 4,880 bytes, 1,024 at a time */
    hear_pieces(1);
    CHECK(stream_wait(&wait, 1, 0) == OK && wait.ready);
    SEND(stream, 0x80, 69, 0, 0xc0, SET - 1, 0x90, 10, 127);
    hear_pieces(20);
    check_sine(__LINE__, 40 + SET - 1);
    CHECK(stream_close(stream) == OK);
    end_all();
    mem_free(set);
}

/* While nothing plays, bytes that come while the thread takes others are taken too. */
static void test_idle(void)
{
    Stream *stream = open_with(pure());

    for (int round = 0; round < 30; round++) {
        for (int i = 0; i < 12; i++) /* so that the thread is busy with them */
            hand_over(stream, 0, pure());
        for (int i = 0; i < 20 + round; i++)
            SEND(stream, 0xc0, 0);
        SEND(stream, 0x90, 69, 127);
        for (int i = 0; i < 2000 && value_of("notes") == 0; i++)
            thread_sleep(1);
        CHECK(value_of("notes") == 1);
        if (value_of("notes") == 0)
            break;
        SEND(stream, 0xb0, 120, 0);
        end_all();
        WAIT_SOON(!value_of("playing"));
    }
    CHECK(stream_close(stream) == OK);
}

/* ---- The close ---- */

static void test_close(void)
{
    /* One that holds: it is let go, and fades. The new stream in its place doesn't reach it. */
    Stream *stream = open_with(slow());

    SEND(stream, 0x90, 69, 127);
    hear_pieces(10);
    check_sine(__LINE__, 69);
    CHECK(stream_close(stream) == OK);
    hear_pieces(2);
    CHECK(value_of("notes") == 1 && loudest(0, heard) > WAVE_LOUDEST / 10);
    stream = open_midi();
    SEND(stream, 0xb0, 120, 0, 0xb0, 7, 0, 0xe0, 0, 0);
    hear_pieces(2);
    CHECK(value_of("notes") == 1 && loudest(0, heard) > WAVE_LOUDEST / 20);
    CHECK(near(frequency(heard), 440, 0.01));
    CHECK(stream_close(stream) == OK);
    unsigned pieces = end_all();
    CHECK(pieces > SILENT_PIECES + 20 && pieces < SILENT_PIECES + 200);

    /* One that would never end. */
    Instrument endless = pure();
    endless.half[0].sustain_release[1] = 0;
    stream = open_with(endless);
    SEND(stream, 0x90, 69, 127, 0x80, 69, 0);
    hear_pieces(50);
    check_sine(__LINE__, 69);
    CHECK(stream_close(stream) == OK);
    hear_pieces(1);
    CHECK(value_of("notes") == 0);
    end_all();
}

static void test_beep(void)
{
    Stream *stream = open_midi();

    listen_again();
    SEND(stream, 0xb0, 0, 1, 0xc0, 0, 0x90, 81, 100);
    CHECK(stream_close(stream) == OK);
    end_all();
    CHECK(loudest(0, 50 * MS) > WAVE_LOUDEST / 4);
    CHECK(near(frequency(50 * MS), hz(81), 0.01));
    CHECK(is_silent_from(400 * MS));
}

/* ---- Many ---- */

static void test_most(void)
{
    Stream *streams[AUDIO_MIDI_STREAMS], *more;

    for (int i = 0; i < AUDIO_MIDI_STREAMS; i++)
        streams[i] = open_midi();
    CHECK(stream_open(MIDI, OPEN_WRITE, &more, 0) == ERROR_TOO_MANY_OPEN && !more);
    CHECK(act("note", 3, "0", "60", "1") == OK); /* it takes no place */
    CHECK(stream_close(streams[1]) == OK);
    streams[1] = open_midi();
    CHECK(stream_open(MIDI, OPEN_WRITE, &more, 0) == ERROR_TOO_MANY_OPEN);
    for (int i = 0; i < AUDIO_MIDI_STREAMS; i++)
        CHECK(stream_close(streams[i]) == OK);
    end_all();
}

/* ---- The driver leaves ---- */

static void test_leaves(void)
{
    Stream *stream = open_with(pure());

    SEND(stream, 0x90, 69, 127);
    hear_pieces(3);
    CHECK(driver_restart(&speaker_driver.common) == OK);
    hear_pieces(20);
    check_sine(__LINE__, 69); /* it goes on */

    devices_borrow(&borrower.common);
    SEND(stream, 0x80, 69, 0, 0x90, 81, 127); /* meanwhile what comes is played too */
    thread_sleep(50);
    CHECK(value_of("notes") == 1);
    devices_return(&borrower.common);
    hear_pieces(20);
    check_sine(__LINE__, 81);
    CHECK(stream_close(stream) == OK);
    end_all();
}

/* ---- The actions ---- */

static void test_actions(void)
{
    CHECK(act("note", 2, "0", "60", NULL) == ERROR_BAD_REQUEST);
    CHECK(act("note", 3, "129", "60", "500") == ERROR_BAD_REQUEST);
    CHECK(act("note", 3, "0", "128", "500") == ERROR_BAD_REQUEST);
    CHECK(act("note", 3, "0", "60", "0") == ERROR_BAD_REQUEST);
    CHECK(act("note", 3, "0", "60", "10001") == ERROR_BAD_REQUEST);
    CHECK(act("note", 3, "piano", "60", "500") == ERROR_BAD_REQUEST);
    CHECK(act("drum", 1, "34", NULL, NULL) == ERROR_BAD_REQUEST);
    CHECK(act("drum", 1, "82", NULL, NULL) == ERROR_BAD_REQUEST);
    CHECK(!is_playing());

    /* An organ holds until it is let go: after 100 ms, 20 pieces. */
    listen_again();
    CHECK(act("note", 3, "16", "69", "100") == OK);
    WAIT_SOON(is_full());
    end_pieces(20);
    CHECK(loudest(15 * PIECE, heard) > WAVE_LOUDEST / 10);
    CHECK(value_of("notes") == 1);
    end_all();
    CHECK(is_silent_from(400 * MS));

    listen_again();
    CHECK(act("drum", 1, "38", NULL, NULL) == OK);
    CHECK(act("note", 3, "128", "81", "10") == OK); /* two at once */
    end_all();
    CHECK(loudest(0, 50 * MS) > WAVE_LOUDEST / 4);

    /* As many as there can be: the first piece takes them all, and nobody ends it. */
    unsigned count = 0;
    while (count < 100 && act("note", 3, "16", "69", "50") == OK)
        count++;
    CHECK(count == 8);
    end_all();
    CHECK(act("note", 3, "16", "69", "50") == OK);
    end_all();
    CHECK(value_of("notes") == 0);
}

/* ---- Threads ---- */

#define WRITERS 4

static atomic_int rounds, writers;

static void run_opener(void *arg)
{
    (void)arg;
    while (atomic_fetch_sub(&rounds, 1) > 0) {
        Stream *stream;
        uint8_t random[256];

        random_bytes(random, sizeof random);
        Error e = stream_open(MIDI, OPEN_WRITE, &stream, 0);
        CHECK(e == OK || e == ERROR_TOO_MANY_OPEN);
        if (e != OK) {
            thread_sleep(1);
            continue;
        }
        SEND(stream, 0x90, random[0] & 127, 127); /* few of the random ones are notes */
        for (int i = 0; i < random[1] % 8; i++)
            CHECK(stream_write(stream, random, random[2 + i], NULL, SOON_US / 1000) == OK);
        CHECK(stream_close(stream) == OK);
        if (random[0] % 8 == 0) {
            e = act("drum", 1, "38", NULL, NULL);
            CHECK(e == OK || e == ERROR_TOO_MANY_OPEN);
        }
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
    end_all(); /* so every note ended */
    CHECK(value_of("notes") == 0);
    test_beep();
}

void kernel_main(void)
{
    make_speaker();
    resolver_init();
    audio_init();
    test_no_driver();
    drivers_start(speaker_drivers);
    test_note();
    test_two();
    test_cut();
    test_with_samples();
    test_full();
    test_idle();
    test_close();
    test_beep();
    test_most();
    test_leaves();
    test_actions();
    test_threads();
    test_end();
}
