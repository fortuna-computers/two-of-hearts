/* How long a piece of 5 ms takes while the drivers run: the synthesizer with all its voices, 4 streams of
 * samples, and both. Then whether both play without a gap while the card is read. */
#include <inttypes.h>

#include "audio/audio.h"
#include "audio/instruments.h"
#include "audio/midi.h"
#include "audio/mixer.h"
#include "audio/notes.h"
#include "audio/samples.h"
#include "audio/synth.h"
#include "c6.h"
#include "devices/disk.h"
#include "log.h"
#include "part.h"
#include "platform_limits.h"
#include "resolver.h"
#include "stream.h"
#include "test.h"

#define RATE 48000
#define SAMPLES 240 /* a piece */
#define PIECES 400

/* A quarter of a core is 1,250 us of each 5 ms, and the mixer needs up to about 250. */
#define ALL_US 1250
#define AVERAGE_US 1000
#define NOISE_US 1250 /* only noise, which no music has */
#define STREAMS_US 250

#define STREAMS 4
#define STREAM_RATE 44100
#define FRAME 4 /* bytes: two channels of 16 bits */
#define PLAY_S 5
#define SECTORS 64 /* that are read at once */
#define RUNNING_US (10 * 1000 * 1000)

static int32_t samples[SAMPLES];

/* All on: both waves have tremolo and vibrato, and the first bends itself and the tenth. */
static Instrument busy(int wave)
{
    Half half = { .flags = { 0xe2, 0xe1 }, .level = { 16, 0 }, .attack_decay = { 0xf1, 0xf1 },
                  .sustain_release = { 0xf1, 0xf1 }, .wave = { (uint8_t)wave, (uint8_t)wave },
                  .feedback = 5 << 1 };

    return (Instrument){ .kind = INSTRUMENT_DOUBLE, .tune = TUNE_NONE + 4, .half = { half, half } };
}

/* Only strings and pads, all double: they sound for as long as they are held. */
static const uint8_t real[] = { 48, 49, 50, 51, 52, 53, 54, 88, 89, 90, 91, 92, 94, 95, 62, 63 };

static void start(Synth *synth, int n, const Instrument *instrument)
{
    const Note note = { .key = (uint8_t)(40 + n), .instrument = instrument };

    synth_start(synth, &note);
}

/* Of the notes that were started. */
static uint32_t measure(Synth *synth, const char *what)
{
    uint64_t sum_us = 0;
    uint32_t slowest_us = 0;

    for (int i = 0; i < PIECES; i++) {
        memset(samples, 0, sizeof samples);
        uint64_t start_us = time_now_us();
        synth_add(synth, samples, SAMPLES);
        uint32_t us = (uint32_t)(time_now_us() - start_us);

        sum_us += us;
        slowest_us = us > slowest_us ? us : slowest_us;
        if (i % 20 == 0)
            thread_sleep(1);
    }
    CHECK(synth_notes(synth) == AUDIO_VOICES / 2);
    log_info("test", "%d voices, %s: %" PRIu32 " us on average, %" PRIu32 " us the slowest",
             AUDIO_VOICES, what, (uint32_t)(sum_us / PIECES), slowest_us);
    return (uint32_t)(sum_us / PIECES);
}

static uint32_t measure_waves(Synth *synth, const char *what, int first_wave, int last_wave)
{
    int wave = first_wave;

    synth_init(synth, AUDIO_VOICES, RATE);
    for (int i = 0; i < AUDIO_VOICES / 2; i++) {
        const Instrument instrument = busy(wave);

        start(synth, i, &instrument);
        wave = wave == last_wave ? first_wave : wave + 1;
    }
    return measure(synth, what);
}

static uint32_t measure_real(Synth *synth)
{
    _Static_assert(sizeof real >= AUDIO_VOICES / 2, "a chord with all the voices");

    synth_init(synth, AUDIO_VOICES, RATE);
    for (int i = 0; i < AUDIO_VOICES / 2; i++)
        start(synth, i, &midi_instruments[real[i]]);
    return measure(synth, "MIDI's instruments");
}

/* ---- Samples ---- */

static const uint8_t header[] = "RIFF\0\0\0\0WAVEfmt \x10\0\0\0\1\0\2\0\x44\xac\0\0"
                                "\x10\xb1\2\0\4\0\x10\0data\xff\xff\xff\xff";
#define HEADER_SIZE (sizeof header - 1) /* without the final zero */
#define TENTH_SIZE (STREAM_RATE / 10 * FRAME)
static uint8_t *tenth; /* of a second */

/* All the voices, as a program writes them: MIDI's instruments, or its own, with AdLib's waves. */
static size_t make_chord(bool own, uint8_t *to)
{
    size_t size = 0;

    for (uint8_t i = 0; i < AUDIO_VOICES / 2; i++) {
        const Instrument instrument = busy(i % 8);
        const uint8_t note[] = { 0xc0, own ? i : real[i], 0x90, (uint8_t)(40 + i), 100 };

        if (own) {
            instrument_to_midi(MIDI_INSTRUMENT, i, &instrument, to + size);
            size += MIDI_INSTRUMENT_SIZE;
        }
        memcpy(to + size, note, sizeof note);
        size += sizeof note;
    }
    return size;
}
#define CHORD_SIZE (AUDIO_VOICES / 2 * (MIDI_INSTRUMENT_SIZE + 5))

/* Its first piece takes the messages. */
static Resource *play_chord(bool own)
{
    static uint8_t chord[CHORD_SIZE];
    size_t size = make_chord(own, chord), done = 0, written;
    Resource *stream;

    CHECK(notes_prepare() && notes_open(&stream) == OK);
    for (; done < size; done += written) {
        CHECK(stream->write(stream, chord + done, size - done, &written) == OK);
        CHECK(notes_take(RATE));
    }
    CHECK(notes_sounding == AUDIO_VOICES / 2);
    return stream;
}

static void end_chord(Resource *stream)
{
    size_t written;

    CHECK(stream->write(stream, "\xb0\x78", 3, &written) == OK); /* silence; the 0 ends the text */
    stream->close(stream);
    CHECK(!notes_take(RATE));
}

/* As the thread does it, but without the thread: the streams are opened behind its back. chord: or NULL. */
static uint32_t measure_streams(Resource *chord, const char *what)
{
    static int16_t piece[SAMPLES];
    Resource *streams[STREAMS];
    uint64_t sum_us = 0;
    uint32_t slowest_us = 0;
    size_t written;
    Mixer mixer;

    for (size_t i = 0; i < TENTH_SIZE; i++)
        tenth[i] = (uint8_t)(i * 7919 >> 4);
    mixer_init(&mixer, RATE);
    CHECK(samples_prepare());
    for (int i = 0; i < STREAMS; i++) {
        CHECK(samples_open(&streams[i]) == OK);
        CHECK(streams[i]->write(streams[i], header, HEADER_SIZE, &written) == OK);
    }
    for (int n = 0; n < PIECES; n++) {
        for (int i = 0; n % 10 == 0 && i < STREAMS; i++)
            streams[i]->write(streams[i], tenth, TENTH_SIZE, &written);
        uint64_t start_us = time_now_us();
        memset(samples, 0, sizeof samples);
        CHECK(samples_add(samples, SAMPLES, RATE));
        if (chord)
            notes_add(samples, SAMPLES, RATE);
        mixer_make(&mixer, samples, SAMPLES, 1, piece);
        uint32_t us = (uint32_t)(time_now_us() - start_us);

        sum_us += us;
        slowest_us = us > slowest_us ? us : slowest_us;
        if (n % 20 == 0)
            thread_sleep(1);
    }
    for (int i = 0; i < STREAMS; i++)
        streams[i]->close(streams[i]);
    while (samples_add(samples, SAMPLES, RATE))
        ;
    CHECK(!chord || notes_sounding == AUDIO_VOICES / 2); /* until the end */
    log_info("test", "%d streams%s: %" PRIu32 " us on average, %" PRIu32 " us the slowest", STREAMS,
             what, (uint32_t)(sum_us / PIECES), slowest_us);
    return (uint32_t)(sum_us / PIECES);
}

/* ---- With the card ---- */

static Device *_Atomic card;
static atomic_int writers;
static atomic_uint sectors_read;

static void card_added(Device *d) { atomic_store(&card, d); }
static void card_removed(Device *d, bool restarting) { (void)d, (void)restarting; }
static DeviceEvents card_events = { "disk", card_added, card_removed };

static void run_writer(void *arg)
{
    Stream *stream;

    (void)arg;
    CHECK(stream_open("/dev/audio/data", OPEN_WRITE, &stream, 0) == OK);
    CHECK(stream_write(stream, header, HEADER_SIZE, NULL, FOREVER) == OK);
    for (int i = 0; i < PLAY_S * 10; i++)
        CHECK(stream_write(stream, tenth, TENTH_SIZE, NULL, FOREVER) == OK);
    CHECK(stream_close(stream) == OK);
    atomic_fetch_sub(&writers, 1);
}

static unsigned value_of(const char *name)
{
    PartValue value;
    ValueData data;

    CHECK(part_value_find(part_find("audio"), name, &value));
    CHECK(part_value_read(&value, &data) == OK);
    return (unsigned)data.unsigned_number;
}

static void test_gaps(void)
{
    uint8_t *sectors = mem_alloc(SECTORS * 512);
    Device *d = atomic_load(&card);

    memset(tenth, 0, TENTH_SIZE); /* nobody has to hear it */
    CHECK(sectors && d);
    if (!sectors || !d)
        return;
    static const uint8_t silent[] = { 0xb0, 7, 0 };
    static uint8_t chord[CHORD_SIZE];
    Stream *notes;
    CHECK(stream_open("/dev/audio/midi", OPEN_WRITE, &notes, 0) == OK);
    CHECK(stream_write(notes, silent, sizeof silent, NULL, FOREVER) == OK);
    CHECK(stream_write(notes, chord, make_chord(false, chord), NULL, FOREVER) == OK);
    atomic_store(&writers, STREAMS);
    for (int i = 0; i < STREAMS; i++)
        CHECK(thread_create("writer", run_writer, NULL, 8192, PRIORITY_NORMAL));
    while (atomic_load(&writers) > 0) {
        /* A card that stops answering fails the test once, and the writers still finish. */
        Error e = device_begin(d);
        if (e == OK) {
            e = disk_read(d, atomic_load(&sectors_read) % 65536, SECTORS, sectors);
            device_end(d);
        }
        CHECK(e == OK);
        if (e != OK) {
            while (atomic_load(&writers) > 0)
                thread_sleep(10);
            break;
        }
        atomic_fetch_add(&sectors_read, SECTORS);
    }
    CHECK(value_of("notes") == AUDIO_VOICES / 2);
    CHECK(stream_close(notes) == OK);
    log_info("test", "%u gaps, %u us the slowest piece, %u MB of the card read", value_of("gaps"),
             value_of("busiest_us"), atomic_load(&sectors_read) / 2048);
    CHECK(value_of("gaps") == 0);

    ThreadInfo threads[32];
    size_t count = threads_list(threads, 32);
    for (size_t i = 0; i < count && i < 32; i++)
        if (strcmp(threads[i].name, "audio") == 0)
            log_info("test", "its thread used %u bytes of stack", (unsigned)threads[i].stack_used);
    mem_free(sectors);
}

/* The measure is with the drivers running, not while they start. */
static void wait_running(void)
{
    uint64_t start_us = time_now_us();

    while (!(atomic_load(&card) && c6_ready()) && time_now_us() - start_us < RUNNING_US)
        thread_sleep(10);
    CHECK(atomic_load(&card) && c6_ready());
}

void kernel_main(void)
{
    Synth *synth = mem_alloc(synth_size(AUDIO_VOICES));

    tenth = mem_alloc(TENTH_SIZE);
    CHECK(synth && tenth);
    if (!synth || !tenth)
        test_end();
    resolver_init();
    audio_init();
    events_register(&card_events);
    drivers_start(platform_drivers);
    wait_running();
    CHECK(measure_waves(synth, "all the waves", 0, WAVE_NOISE) < AVERAGE_US);
    CHECK(measure_waves(synth, "AdLib's waves", 0, 7) < AVERAGE_US);
    CHECK(measure_waves(synth, "only noise", WAVE_NOISE, WAVE_NOISE) < NOISE_US);
    CHECK(measure_real(synth) < AVERAGE_US);
    CHECK(measure_streams(NULL, "") < STREAMS_US);
    Resource *chord = play_chord(false);
    CHECK(measure_streams(chord, " and all the voices, MIDI's instruments") < ALL_US);
    end_chord(chord);
    chord = play_chord(true);
    CHECK(measure_streams(chord, " and all the voices, AdLib's waves") < ALL_US);
    end_chord(chord);
    test_gaps();
    test_end();
}
