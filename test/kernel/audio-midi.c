/* MIDI messages to notes, and the ready-made instruments, by what the synthesizer plays. */
#include "audio/midi.h"

#include "audio/instruments.h"
#include "crc32.h"
#include "kernel.h"

#include "audio-sound.h"

#define VOICES 32
#define LISTEN 4800 /* 100 ms */

#define PEDAL 64
#define OURS 1 /* the bank */

static Midi midi, other;

static void send(Midi *to, const uint8_t *bytes, size_t size)
{
    midi_take(to, synth, bytes, size);
}

#define SEND_TO(to, ...) send(to, (const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ }))
#define SEND(...) SEND_TO(&midi, __VA_ARGS__)

/* ---- Instruments that are easy to measure ---- */

/* A pure sine at the loudest, from the first sample until it is let go, and then gone at once. */
static Instrument pure(void)
{
    return (Instrument){ .tune = TUNE_NONE,
                         .half[0] = { .flags = { 1, 1 | WAVE_HOLDS },
                                      .attack_decay = { 0x00, 0xf0 },
                                      .sustain_release = { 0x0f, 0x0f } } };
}

/* The same, always with this key: tells which instrument plays. */
static Instrument pure_at(int key)
{
    Instrument i = pure();

    i.kind = INSTRUMENT_FIXED;
    i.note = (uint8_t)key;
    return i;
}

static void hand_over(Midi *to, uint8_t kind, uint8_t number, Instrument instrument)
{
    uint8_t message[MIDI_INSTRUMENT_SIZE];

    instrument_to_midi(kind, number, &instrument, message);
    send(to, message, sizeof message);
}

static void begin(void)
{
    midi_end(&midi, synth);
    synth_init(synth, VOICES, RATE);
    midi_init(&midi);
}

/* All 16 channels begin with instrument 0: here a pure sine. Channel 1 is at its loudest. */
static void begin_pure(void)
{
    begin();
    hand_over(&midi, MIDI_INSTRUMENT, 0, pure());
    SEND(0xb0, 7, 127);
}

/* ---- What sounds ---- */

static double pitch(void)
{
    listen(LISTEN);
    return frequency(LISTEN);
}

static double level(void)
{
    listen(LISTEN);
    return (double)loudest(0, LISTEN) / WAVE_LOUDEST;
}

/* After those that were let go, with a fast release, are gone. */
static unsigned notes(void)
{
    skip(480);
    return synth_notes(synth);
}

static double hz(double key)
{
    return 440 * power_of_2((key - 69) / 12);
}

/* 40 * log10(127 / value) dB. */
static double part(int value)
{
    return value * value / (127.0 * 127);
}

#define PITCH(key) CHECK(near(pitch(), hz(key), 0.001))
#define LEVEL(expected) CHECK(near(level(), expected, 0.01))

/* ---- Notes ---- */

static void check_notes(void)
{
    begin_pure();
    SEND(0x90, 69, 127);
    CHECK(notes() == 1);
    PITCH(69);
    LEVEL(1);
    SEND(0x80, 68, 64); /* another key, another channel */
    SEND(0x81, 69, 64);
    CHECK(notes() == 1);
    SEND(0x80, 69, 64);
    CHECK(notes() == 0);
    SEND(0x90, 60, 127);
    PITCH(60);
    SEND(0x90, 60, 0); /* velocity 0 */
    CHECK(notes() == 0);

    /* How hard a key is struck, all of it: the table. */
    for (int velocity = 1; velocity < 128; velocity++) {
        SEND(0x90, 69, velocity);
        listen(480);
        double heard = loudest(0, 480), expected = WAVE_LOUDEST * part(velocity);
        CHECK(heard - expected < 1.5 + expected / 200 && expected - heard < 1.5 + expected / 200);
        SEND(0x80, 69, 0);
        CHECK(notes() == 0);
    }

    /* The same key twice: both go. */
    SEND(0x90, 69, 100, 0x90, 69, 100);
    CHECK(notes() == 2);
    SEND(0x80, 69, 0);
    CHECK(notes() == 0);

    /* Without the first byte. */
    SEND(0x90, 60, 100, 64, 100, 67, 100, 64, 0);
    CHECK(notes() == 2);
    SEND(60, 0, 67, 0);
    CHECK(notes() == 0);

    /* At first the volume is 100, and the other channels have it. */
    SEND(0x93, 69, 127);
    LEVEL(part(100));
}

/* What isn't for us, or is broken: a note before and after plays as if it weren't there. */
static void check_skipped(void)
{
    static const struct {
        uint8_t size, bytes[24];
    } skipped[] = {
        { 3, { 0xa0, 69, 1 } },
        { 5, { 0xa0, 69, 1, 70, 1 } },
        { 2, { 0xd0, 1 } },
        { 4, { 0xd0, 1, 2, 3 } },
        { 3, { 0xb0, 1, 127 } },
        { 3, { 0xb0, 10, 0 } },
        { 3, { 0xb0, 32, 1 } },
        { 3, { 0xb0, 119, 0 } },
        { 3, { 0xb0, 122, 0 } },
        { 2, { 0xf1, 69 } },
        { 3, { 0xf2, 69, 100 } },
        { 2, { 0xf3, 69 } },
        { 1, { 0xf4 } },
        { 1, { 0xf5 } },
        { 1, { 0xf6 } },
        { 1, { 0xf7 } },
        { 5, { 0xf6, 60, 100, 62, 100 } }, /* nothing before these */
        { 2, { 0xf0, 0xf7 } },
        { 6, { 0xf0, 0x7e, 0x7f, 9, 3, 0xf7 } },
        { 5, { 0xf0, 0x7e, 9, 1, 0xf7 } },
        { 4, { 0xf0, 1, 2, 3 } }, /* never ends */
        { 2, { 0x90, 60 } },
        { 3, { 0x90, 60, 0xf6 } },
        /* What many .mid files begin with: Roland's and Yamaha's. */
        { 11, { 0xf0, 0x41, 0x10, 0x42, 0x12, 0x40, 0, 0x7f, 0, 0x41, 0xf7 } },
        { 9, { 0xf0, 0x43, 0x10, 0x4c, 0, 0, 0x7e, 0, 0xf7 } },
        { 8, { 0xf0, 0x7f, 0x7f, 4, 1, 0, 0x10, 0xf7 } },
    };

    for (size_t i = 0; i < sizeof skipped / sizeof *skipped; i++) {
        begin_pure();
        SEND(0x90, 69, 127);
        send(&midi, skipped[i].bytes, skipped[i].size);
        CHECK(notes() == 1);
        PITCH(69);
        LEVEL(1);
        SEND(0x80, 69, 0, 0x90, 60, 127);
        CHECK(notes() == 1);
        PITCH(60);
        LEVEL(1);
    }

    /* F0 to F7 forget the first byte, and at the beginning there is none. */
    begin();
    SEND(60, 100, 62, 100);
    SEND(0x90, 60, 100, 0xf0, 1, 0xf7, 62, 100);
    CHECK(notes() == 1);

    /* F0 of any length. */
    begin_pure();
    SEND(0xf0);
    for (int i = 0; i < 1000; i++)
        SEND(0x7d);
    SEND(0xf7, 0x90, 69, 127);
    PITCH(69);

    /* F8 to FF, anywhere. */
    begin();
    uint8_t message[MIDI_INSTRUMENT_SIZE];
    const Instrument instrument = pure_at(57);
    instrument_to_midi(MIDI_INSTRUMENT, 0, &instrument, message);
    for (size_t i = 0; i < sizeof message; i++) {
        send(&midi, &message[i], 1);
        SEND((uint8_t)(0xf8 + i % 8));
    }
    SEND(0x90, 0xf8, 69, 0xfe, 127, 0xff, 70, 0xfa, 127);
    CHECK(notes() == 2);
    PITCH(57);
}

/* ---- Instruments and channels ---- */

static void check_instruments(void)
{
    begin();
    for (int n = 0; n < 128; n += 127)
        hand_over(&midi, MIDI_INSTRUMENT, (uint8_t)n, pure_at(50 + n / 10));

    /* From the next note on. */
    SEND(0x90, 69, 100);
    PITCH(50);
    SEND(0xc0, 127);
    PITCH(50);
    SEND(0x80, 69, 0, 0x90, 69, 100);
    CHECK(notes() == 1);
    PITCH(62);
    SEND(0x80, 69, 0, 0x91, 69, 100); /* another channel */
    CHECK(notes() == 1);
    PITCH(50);
    SEND(0x81, 69, 0);

    /* Our bank, from the next instrument on. A program's own don't replace it. */
    SEND(0xb0, 0, OURS, 0x90, 69, 100);
    PITCH(62);
    SEND(0x80, 69, 0);
    for (int n = 0; n < 128; n += 127) {
        SEND(0xc0, n, 0x90, 81, 100);
        CHECK(near(pitch(), 880, 0.02));
        skip(RATE * 3 / 10 - LISTEN);
        CHECK(synth_notes(synth) == 0); /* the beep ends by itself */
    }
    SEND(0xb0, 0, 0, 0x90, 81, 100);
    CHECK(near(pitch(), 880, 0.02));
    SEND(0xc0, 127, 0x90, 69, 100);
    skip(RATE * 3 / 10);
    PITCH(62);

    for (int bank = 2; bank < 128; bank += 60) { /* any other is MIDI's */
        begin_pure();
        SEND(0xb0, 0, bank, 0xc0, 0, 0x90, 69, 127);
        PITCH(69);
        CHECK(notes() == 1);
    }

    /* The beep ends by itself, in any octave. */
    for (int key = 36; key <= 108; key += 12) {
        begin();
        SEND(0xb0, 0, OURS, 0xc0, 0, 0x90, key, 127);
        skip(RATE / 10);
        CHECK(synth_notes(synth) == 1);
        skip(RATE / 5);
        CHECK(synth_notes(synth) == 0);
    }
}

static void check_drums(void)
{
    begin();
    SEND(0x99, 34, 127, 0x99, 82, 127, 0x99, 0, 127, 0x99, 127, 127);
    CHECK(notes() == 0);
    for (int key = DRUM_FIRST; key <= DRUM_LAST; key++) {
        begin();
        SEND(0x99, key, 127);
        CHECK(synth_notes(synth) == 1);
    }

    /* A program's own, also of a key that had none. */
    begin();
    hand_over(&midi, MIDI_DRUM, 38, pure_at(69));
    hand_over(&midi, MIDI_DRUM, 0, pure_at(57));
    hand_over(&midi, MIDI_INSTRUMENT, 38, pure_at(50));
    SEND(0xb9, 7, 127, 0x99, 38, 127);
    LEVEL(1);
    PITCH(69);
    SEND(0xe9, 0, 127, 0xb9, 0, OURS, 0xc9, 5); /* no bend, no instrument */
    PITCH(69);
    SEND(0x89, 38, 0);
    CHECK(notes() == 0);
    SEND(0xb9, 11, 64, 0x99, 38, 127); /* but its loudness */
    PITCH(69);
    LEVEL(part(64));
    SEND(0x89, 38, 0, 0x99, 0, 127);
    PITCH(57);
}

/* ---- What a channel has ---- */

static void check_bend(void)
{
    begin_pure();
    SEND(0x90, 69, 127, 0xe0, 0, 96); /* half of 2 semitones, while it sounds */
    PITCH(70);
    SEND(0x80, 69, 0, 0x90, 60, 127); /* and in the next */
    CHECK(notes() == 1);
    PITCH(61);
    SEND(0xe0, 0, 0);
    PITCH(58);
    SEND(0xe0, 127, 127);
    PITCH(62);
    SEND(0xe0, 0, 64);
    PITCH(60);
    SEND(0xe1, 0, 0); /* another channel */
    PITCH(60);

    /* How far, also for the present bend. */
    SEND(0xe0, 0, 96, 0xb0, 101, 0, 100, 0, 6, 12);
    PITCH(66);
    SEND(0xb0, 6, 0);
    PITCH(60);
    SEND(0xb0, 6, 127); /* 24 is the most */
    PITCH(72);
    /* Other parameters, also those of the makers, and at first none is chosen. */
    SEND(0xb0, 100, 1, 6, 2, 100, 0, 99, 0, 6, 2, 101, 0, 100, 127, 6, 2);
    PITCH(72);
    begin_pure();
    SEND(0xb0, 6, 12, 0x90, 60, 127, 0xe0, 0, 96);
    PITCH(61);
}

static void check_loudness(void)
{
    begin_pure();
    SEND(0x90, 69, 127, 0xb0, 7, 64);
    LEVEL(part(64));
    SEND(0xb0, 11, 90);
    LEVEL(part(64) * part(90));
    SEND(0x90, 69, 0, 0x90, 69, 100);
    skip(480);
    LEVEL(part(64) * part(90) * part(100));
    SEND(0xb0, 7, 0);
    skip(480);
    CHECK(level() == 0);
    SEND(0xb0, 7, 127, 11, 127);
    skip(480);
    LEVEL(part(100));
    SEND(0xb0, 11, 0);
    skip(480);
    CHECK(level() == 0);
    CHECK(synth_notes(synth) == 1);
}

static void check_pedal(void)
{
    begin_pure();
    SEND(0xb0, PEDAL, 64, 0x90, 60, 127, 64, 127, 60, 0);
    CHECK(notes() == 2);
    SEND(0xb0, PEDAL, 100); /* still down */
    CHECK(notes() == 2);
    SEND(0xb0, PEDAL, 63); /* only 60 was let go */
    CHECK(notes() == 1);
    PITCH(64);
    SEND(0x80, 64, 0);
    CHECK(notes() == 0);

    /* The same key again: the one that only the pedal held ends, and the new one is held. */
    SEND(0xb0, PEDAL, 127, 0x90, 60, 127, 60, 0, 60, 127);
    CHECK(notes() == 1);
    SEND(0xb0, PEDAL, 0);
    CHECK(notes() == 1);
    SEND(0x80, 60, 0);
    CHECK(notes() == 0);
    SEND(0xb0, PEDAL, 127, 0x90, 60, 127, 60, 0, 60, 127, 60, 0);
    CHECK(notes() == 1);
    SEND(0xb0, PEDAL, 0);
    CHECK(notes() == 0);

    /* One channel's only. */
    SEND(0xb0, PEDAL, 127, 0x91, 60, 127, 60, 0);
    CHECK(notes() == 0);

    /* All let go: the pedal holds them. */
    SEND(0x90, 0, 127, 60, 127, 127, 127, 0xb0, 123, 0);
    CHECK(notes() == 3);
    SEND(0x90, 62, 127, 0xb0, PEDAL, 0);
    CHECK(notes() == 1);
    PITCH(62);
}

static void check_all_off(void)
{
    static const uint8_t all_off[] = { 120, 123, 124, 125, 126, 127 };

    for (size_t i = 0; i < sizeof all_off; i++) {
        begin_pure();
        SEND(0x90, 60, 127, 64, 127, 0x91, 67, 127, 0xb0, all_off[i], 0);
        CHECK(notes() == 1);
        PITCH(67);
    }

    /* 120 is at once, whatever the release and the pedal. */
    begin();
    Instrument endless = pure();
    endless.half[0].sustain_release[1] = 0;
    hand_over(&midi, MIDI_INSTRUMENT, 0, endless);
    SEND(0xb0, PEDAL, 127, 0x90, 60, 127, 0xb0, 120, 0);
    CHECK(synth_notes(synth) == 0);

    /* 121: bend, expression and pedal, but not the volume, the instrument and how far a bend goes. */
    begin_pure();
    hand_over(&midi, MIDI_INSTRUMENT, 3, pure());
    SEND(0xc0, 3, 0xb0, 7, 64, 11, 64, PEDAL, 127, 101, 0, 100, 0, 6, 12, 0xe0, 0, 96);
    SEND(0x90, 60, 127, 60, 0, 69, 127, 0xb0, 121, 0);
    CHECK(notes() == 1);
    PITCH(69);
    LEVEL(part(64));
    SEND(0xe0, 0, 96);
    PITCH(75);

    /* The reset: all as at first, silence included. */
    hand_over(&midi, MIDI_INSTRUMENT, 0, endless);
    SEND(0xb1, 7, 1, 0x91, 60, 127);
    SEND(0xf0, 0x7e, 0x7f, 9, 1, 0xf7);
    CHECK(synth_notes(synth) == 0);
    CHECK(midi.own == NULL);
    SEND(69, 100);
    CHECK(synth_notes(synth) == 0);
    hand_over(&midi, MIDI_INSTRUMENT, 0, pure());
    for (int channel = 0; channel < 2; channel++) {
        SEND((uint8_t)(0x90 | channel), 69, 127, (uint8_t)(0xe0 | channel), 0, 96);
        PITCH(70);
        LEVEL(part(100));
        SEND((uint8_t)(0x80 | channel), 69, 0);
        CHECK(notes() == 0);
    }
}

/* ---- A program's own instruments ---- */

/* The message of pure_at(81), with one byte changed, does nothing. */
static void check_refused(size_t at, uint8_t value)
{
    const Instrument instrument = pure_at(81);
    uint8_t message[MIDI_INSTRUMENT_SIZE];

    instrument_to_midi(MIDI_INSTRUMENT, 0, &instrument, message);
    message[at] = value;
    begin();
    hand_over(&midi, MIDI_INSTRUMENT, 0, pure_at(69));
    send(&midi, message, sizeof message);
    SEND(0x90, 60, 127);
    CHECK(notes() == 1);
    PITCH(69);
}

/* Where a byte of the Instrument is in the message. */
#define UPPER(member) (6 + 2 * offsetof(Instrument, member))
#define LOWER(member) (UPPER(member) + 1)

static void check_own(void)
{
    const Instrument instrument = pure_at(81);
    uint8_t message[MIDI_INSTRUMENT_SIZE + 1];

    /* The example of doc/internals/audio.md: a sine as instrument 5, and a note of it. */
    static const uint8_t example[] = {
        0xf0, 0x7d, 0x32, 0x48, 0x01, 0x05, 0x00, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x01, 0x02, 0x01,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0f, 0x00, 0x00, 0x00, 0x00, 0x0f, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xf7, 0xc0, 0x05, 0x90,
        0x45, 0x7f,
    };
    begin();
    send(&midi, example, sizeof example);
    PITCH(69);
    LEVEL(part(100));
    CHECK(near(amount_of(440, LISTEN), WAVE_LOUDEST * part(100), 0.01));

    instrument_to_midi(MIDI_DRUM, 38, &instrument, message);
    CHECK(memcmp(message, (const uint8_t[]){ 0xf0, 0x7d, 0x32, 0x48, 2, 38, 0, 2, 5, 1, 8, 0 }, 12) == 0);
    CHECK(message[MIDI_INSTRUMENT_SIZE - 1] == 0xf7);

    /* All of its bytes arrive. */
    begin();
    hand_over(&midi, MIDI_INSTRUMENT, 5, midi_instruments[40]);
    SEND(0xc0, 5, 0x90, 69, 127);
    listen(LISTEN);
    uint32_t checksum = crc32(0, samples, LISTEN * sizeof *samples);
    begin();
    SEND(0xc0, 40, 0x90, 69, 127);
    listen(LISTEN);
    CHECK(crc32(0, samples, LISTEN * sizeof *samples) == checksum);

    /* Replaced, for the next notes, on all channels. */
    begin();
    hand_over(&midi, MIDI_INSTRUMENT, 7, pure_at(69));
    SEND(0xcf, 7, 0x9f, 60, 127);
    PITCH(69);
    hand_over(&midi, MIDI_INSTRUMENT, 7, pure_at(81));
    PITCH(69);
    SEND(0x8f, 60, 0, 0x9f, 60, 127);
    CHECK(notes() == 1);
    PITCH(81);

    /* Not in another stream. Neither do the messages of one change the notes of the other. */
    begin_pure();
    midi_init(&other);
    SEND_TO(&other, 0x90, 60, 127);
    CHECK(synth_notes(synth) == 1);
    listen(LISTEN);
    CHECK(amount_of(2 * hz(60), LISTEN) > WAVE_LOUDEST / 50); /* a piano, not a sine */
    SEND(0x80, 60, 0, 0xb0, 120, 0, 0xf0, 0x7e, 0, 9, 1, 0xf7);
    CHECK(synth_notes(synth) == 1);
    midi_end(&other, synth);

    /* Wrong ones. */
    check_refused(1, 0x7e);
    check_refused(2, 0x33);
    check_refused(3, 0x49);
    check_refused(4, 0);
    check_refused(4, 3);
    check_refused(5, 1); /* right, but of another instrument */
    check_refused(UPPER(half[1].offset), 16);
    check_refused(LOWER(half[1].offset), 127);
    check_refused(LOWER(kind), INSTRUMENT_FIXED | 4);
    check_refused(UPPER(kind), 8);
    check_refused(UPPER(note), 8);
    for (int wave = 0; wave < 2; wave++) {
        check_refused(LOWER(half[0].wave) + 2 * (size_t)wave, 9);
        check_refused(UPPER(half[1].wave) + 2 * (size_t)wave, 1);
    }
    for (int more = -1; more <= 1; more += 2) { /* a byte less, a byte more */
        begin();
        hand_over(&midi, MIDI_INSTRUMENT, 0, pure_at(69));
        instrument_to_midi(MIDI_INSTRUMENT, 0, &instrument, message);
        message[MIDI_INSTRUMENT_SIZE - 1] = 0;
        message[MIDI_INSTRUMENT_SIZE - 1 + more] = 0xf7;
        send(&midi, message, (size_t)(MIDI_INSTRUMENT_SIZE + more));
        SEND(0x90, 60, 127);
        PITCH(69);
    }
    /* Noise, and a fixed note over 127 that isn't used, are right. */
    begin();
    Instrument noise = pure();
    noise.note = 200;
    noise.half[0].wave[1] = WAVE_NOISE;
    hand_over(&midi, MIDI_INSTRUMENT, 0, noise);
    CHECK(midi.own != NULL);
}

static void check_no_memory(void)
{
    struct Block {
        struct Block *next;
    } *blocks = NULL, *block;

    begin();
    for (size_t size = 1024 * 1024; size >= sizeof *block;)
        if ((block = mem_alloc(size)) != NULL) {
            block->next = blocks;
            blocks = block;
        } else {
            size /= 2;
        }
    hand_over(&midi, MIDI_INSTRUMENT, 0, pure_at(69));
    CHECK(midi.own == NULL);
    while ((block = blocks) != NULL) {
        blocks = block->next;
        mem_free(block);
    }
    SEND(0x90, 60, 127); /* the piano */
    CHECK(notes() == 1);
    SEND(0xb0, 120, 0);
    CHECK(notes() == 0);
    hand_over(&midi, MIDI_INSTRUMENT, 0, pure_at(69));
    SEND(0x90, 60, 127);
    PITCH(69);
}

static void check_end(void)
{
    /* What fades goes on, what holds is let go, under the pedal too; and without its memory. */
    begin();
    Instrument slow = pure();
    slow.half[0].sustain_release[1] = 0x06;
    hand_over(&midi, MIDI_INSTRUMENT, 0, slow);
    SEND(0xb0, PEDAL, 127, 0x90, 69, 127, 0x91, 60, 127, 60, 0);
    midi_end(&midi, synth);
    CHECK(midi.own == NULL);
    midi_init(&midi);
    CHECK(notes() == 2);
    skip(2 * RATE);
    CHECK(synth_notes(synth) == 0);
}

/* ---- Any cut, any bytes ---- */

static uint32_t state;

static uint8_t next_byte(void)
{
    state = state * 1103515245 + 12345;
    return (uint8_t)(state >> 16);
}

static size_t make_messages(uint8_t *bytes, size_t size)
{
    size_t at = 0;

    state = 1;
    while (at + MIDI_INSTRUMENT_SIZE <= size) {
        int channel = next_byte() % 3 == 0 ? 9 : next_byte() % 3;
        uint8_t what = next_byte() % 32;

        if (what == 0) {
            Instrument instrument = midi_instruments[next_byte() % 128];
            instrument.half[0].feedback ^= 2;
            instrument_to_midi(next_byte() % 2 + 1, next_byte() % 128, &instrument, bytes + at);
            at += MIDI_INSTRUMENT_SIZE;
            continue;
        }
        static const uint8_t controls[] = { 0, 6, 7, 11, 64, 100, 101, 120, 121, 123 };
        uint8_t type = what < 18 ? 0x90 : what < 22 ? 0x80 : what < 26 ? 0xb0 : what < 29 ? 0xe0 : 0xc0;
        bytes[at++] = (uint8_t)(type | channel);
        for (int n = next_byte() % 3; n >= 0; n--) { /* some without the first byte */
            bytes[at++] = type == 0xb0 ? controls[next_byte() % sizeof controls] : next_byte() % 128;
            if (type != 0xc0)
                bytes[at++] = next_byte() % 128;
        }
        if (what == 31)
            bytes[at++] = 0xf8;
    }
    return at;
}

/* 1 ms of sound after every 32 bytes, which arrive in pieces of up to so many. */
static uint32_t play_in_pieces(const uint8_t *bytes, size_t size, size_t most)
{
    uint32_t checksum = 0;

    begin();
    for (size_t at = 0; at < size;) {
        size_t end = at + 32 < size ? at + 32 : size;

        while (at < end) {
            size_t piece = most > 1 ? next_byte() % most + 1 : 1;
            piece = piece < end - at ? piece : end - at;
            send(&midi, bytes + at, piece);
            at += piece;
        }
        listen(48);
        checksum = crc32(checksum, samples, 48 * sizeof *samples);
    }
    CHECK(synth_notes(synth) > 0);
    return checksum;
}

static void check_pieces(void)
{
    static uint8_t bytes[2048];
    size_t size = make_messages(bytes, sizeof bytes);
    uint32_t checksum = play_in_pieces(bytes, size, 1);

    for (size_t most = 2; most < 40; most += 6)
        CHECK(play_in_pieces(bytes, size, most) == checksum);
}

static void check_random(void)
{
    uint8_t *bytes = mem_alloc(64); /* on its own, for make test-memory */

    CHECK(bytes);
    if (!bytes)
        return;
    begin();
    for (int n = 0; n < 1024 * 1024 / 64; n++) {
        random_bytes(bytes, 64);
        for (int i = 0; n % 2 == 0 && i < 64; i++) /* more whole messages */
            bytes[i] &= bytes[i] >= 0x80 && i % 3 ? 0x7f : 0xff;
        send(&midi, bytes, 64);
        listen(16);
    }
    mem_free(bytes);
    SEND(0xf0, 0x7e, 0, 9, 1, 0xf7, 0x90, 69, 127);
    CHECK(notes() == 1);
    CHECK(level() > 0.05);
}

/* ---- The ready-made instruments ---- */

/* The piano, an organ, the flute, the trumpet and the violin are in MIDI's octave: 440 Hz for note
 * 69, with its multiples. */
static void check_octave(void)
{
    static const uint8_t programs[] = { 0, 16, 73, 56, 40 };

    for (size_t i = 0; i < sizeof programs; i++)
        for (int key = 60; key <= 69; key += 9) {
            begin();
            SEND(0xb0, 7, 127, 0xc0, programs[i], 0x90, key, 127);
            skip(RATE / 5);
            listen(LISTEN);
            double first = amount_of(hz(key), LISTEN);
            CHECK(first > WAVE_LOUDEST / 30);
            CHECK(amount_of(hz(key) / 2, LISTEN) < first / 3);
            CHECK(amount_of(hz(key) * 1.5, LISTEN) < first / 3);
        }
}

/* Heard, within what 4 waves can give, and silent within 30 s of being let go. */
static void check_sound(int channel, int number, int key)
{
    const uint8_t on = (uint8_t)(0x90 | channel);
    int32_t top = 0;
    unsigned count = 0;

    begin();
    SEND((uint8_t)(0xb0 | channel), 7, 127, (uint8_t)(0xc0 | channel), number, on, key, 127);
    for (int i = 0; i < 10; i++) {
        listen(LISTEN);
        top = loudest(0, LISTEN) > top ? loudest(0, LISTEN) : top;
    }
    SEND(on, key, 0);
    for (; synth_notes(synth) > 0 && count < 30 * RATE; count += LISTEN)
        listen(LISTEN);
    if (top <= WAVE_LOUDEST / 10 || top > 4 * WAVE_LOUDEST || synth_notes(synth) > 0) {
        char text[80];
        snprintf(text, sizeof text, "channel %d, instrument %d, key %d: %d at the loudest\n", channel,
                 number, key, (int)top);
        test_print(text);
        CHECK(!"the instrument sounds and ends");
    }
}

static void check_table(void)
{
    for (int number = 0; number < 128; number++)
        for (int key = 36; key <= 84; key += 24)
            check_sound(0, number, key);
    for (int key = DRUM_FIRST; key <= DRUM_LAST; key++)
        check_sound(9, 0, key);
}

void kernel_main(void)
{
    synth = mem_alloc(synth_size(VOICES));
    samples = mem_alloc(SAMPLES_MAX * sizeof *samples);
    CHECK(synth && samples);
    if (!synth || !samples)
        test_end();
    synth_init(synth, VOICES, RATE);
    midi_init(&midi);
    check_notes();
    check_skipped();
    check_instruments();
    check_drums();
    check_bend();
    check_loudness();
    check_pedal();
    check_all_off();
    check_own();
    check_no_memory();
    check_end();
    check_pieces();
    check_random();
    check_octave();
    check_table();
    midi_end(&midi, synth);
    mem_free(synth);
    mem_free(samples);
    test_end();
}
