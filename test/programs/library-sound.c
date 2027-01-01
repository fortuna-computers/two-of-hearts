/* The sound of base2h, by a program that uses the library: test/kernel/library-sound.c starts it, and listens. The
 * first argument is a letter that says which. Returns 0, or the line of the first thing that wasn't as it should,
 * which it also logs. */
#include <string.h>

#include "base2h/base2h.h"
#include "calls.h"
#include "program.h"
#include "res2h/res2h.h"

#define NEED(condition)            \
    do {                           \
        if (!(condition))          \
            return fail(__LINE__); \
    } while (0)

static int fail(int line)
{
    char text[] = "failed in line 0000";

    for (int i = 0, rest = line; i < 4; i++, rest /= 10)
        text[sizeof text - 2 - i] = (char)('0' + rest % 10);
    LOG(text);
    return line;
}

static void pause_ms(uint32_t ms)
{
    res2h_wait(NULL, 0, ms);
}

/* ---- Samples ---- */

#define TONE_HZ 500
#define MOST 38400 /* 200 ms in the largest format */

static uint8_t samples[MOST];

/* A square wave in this format. Returns how many bytes. */
static size_t make_tone(int rate, int channels, int bits, int ms)
{
    size_t at = 0;

    for (int i = 0; i < rate / 1000 * ms; i++) {
        bool high = i % (rate / TONE_HZ) < rate / TONE_HZ / 2;

        for (int channel = 0; channel < channels; channel++) {
            int16_t sample = high ? 8000 : -8000;

            if (bits == 8) {
                samples[at++] = high ? 192 : 64;
            } else {
                memcpy(samples + at, &sample, sizeof sample);
                at += sizeof sample;
            }
        }
    }
    return at;
}

static const struct {
    int rate, channels, bits;
} formats[] = { { 8000, 1, 8 }, { 8000, 2, 16 }, { 48000, 1, 16 }, { 48000, 2, 8 }, { 48000, 2, 16 } };

/* 200 ms of the tone, in the format of this number. */
static int tone(int format)
{
    B2hSound *sound;
    size_t size = make_tone(formats[format].rate, formats[format].channels, formats[format].bits, 200);

    NEED(b2h_sound_open(formats[format].rate, formats[format].channels, formats[format].bits, &sound) == OK);
    NEED(b2h_sound_write(sound, samples, size, FOREVER) == OK);
    b2h_sound_close(sound);
    return 0;
}

static int wrong_formats(void)
{
    static const int wrong[][3] = { { 7999, 1, 16 },  { 48001, 1, 16 }, { 48000, 0, 16 },
                                    { 48000, 3, 16 }, { 48000, 1, 24 }, { 48000, 65537, 16 } };
    B2hSound *sound;

    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        sound = (B2hSound *)samples; /* it must become NULL */
        NEED(b2h_sound_open(wrong[i][0], wrong[i][1], wrong[i][2], &sound) == ERROR_SOUND_FORMAT && !sound);
    }
    b2h_sound_close(NULL);
    return 0;
}

static int too_many(void)
{
    B2hSound *sounds[8], *ninth;
    B2hNotes *notes[8], *ninth_notes;

    for (int i = 0; i < 8; i++)
        NEED(b2h_sound_open(8000, 1, 8, &sounds[i]) == OK);
    NEED(b2h_sound_open(8000, 1, 8, &ninth) == ERROR_TOO_MANY_OPEN && !ninth);

    Wait wait = { .handle = b2h_sound_handle(sounds[0]), .wanted = WAIT_WRITE };

    NEED(res2h_wait(&wait, 1, 0) == OK && wait.ready);
    for (int i = 0; i < 8; i++)
        b2h_sound_close(sounds[i]);

    for (int i = 0; i < 8; i++)
        NEED(b2h_sound_notes_open(&notes[i]) == OK);
    NEED(b2h_sound_notes_open(&ninth_notes) == ERROR_TOO_MANY_OPEN && !ninth_notes);
    NEED(b2h_sound_beep() == ERROR_TOO_MANY_OPEN);
    for (int i = 0; i < 8; i++)
        b2h_sound_notes_close(notes[i]);
    b2h_sound_notes_close(NULL);
    return 0;
}

/* The function of process_on_signal only counts. */
static volatile int interrupted;

static void on_message(void)
{
    interrupted++;
}

/* A program that has a function for its messages must have its signals open: /proc/12/signals. */
static Error open_signals(void)
{
    char path[32] = "/proc/", digits[12];
    size_t size = 6, count = 0;
    Stream *signals;

    for (int rest = process_own()->number; rest; rest /= 10)
        digits[count++] = (char)('0' + rest % 10);
    while (count)
        path[size++] = digits[--count];
    memcpy(path + size, "/signals", sizeof "/signals");
    return res2h_stream_open(path, OPEN_READ, &signals, 0);
}

/* 400 ms, of which half has to wait; a message comes meanwhile. */
static int write_interrupted(void)
{
    B2hSound *sound;
    size_t size = make_tone(8000, 1, 8, 400);

    NEED(b2h_sound_open(8000, 1, 8, &sound) == OK);
    NEED(open_signals() == OK);
    NEED(process_on_signal(on_message) == OK);
    LOG("waiting");
    NEED(b2h_sound_write(sound, samples, size, FOREVER) == OK);
    NEED(interrupted == 1);
    b2h_sound_close(sound);
    return 0;
}

/* ---- Notes ---- */

static const B2hInstrument instruments[] = { B2H_PIANO, B2H_CHURCH_ORGAN, B2H_XYLOPHONE, B2H_GUN_SHOT, B2H_BEEP };

/* One note of the instrument with this number above, by the library. The instruments have no vibrato or tremolo,
 * whose phase goes on from one note to the next. */
static int note(int which)
{
    B2hNotes *notes;

    NEED(b2h_sound_notes_open(&notes) == OK);
    NEED(b2h_sound_notes_instrument(notes, instruments[which]) == OK);
    NEED(b2h_sound_notes_play(notes, 69, 100) == OK);
    pause_ms(50);
    NEED(b2h_sound_notes_let_go(notes, 69) == OK);
    b2h_sound_notes_close(notes);
    return 0;
}

/* The same, by the bytes that the library must write. */
static int note_by_bytes(int which)
{
    bool ours = instruments[which] == B2H_BEEP;
    const uint8_t choose[] = { 0xb0, 0, ours, 0xc0, ours ? 0 : (uint8_t)instruments[which] };
    static const uint8_t play[] = { 0x90, 69, 100 }, let_go[] = { 0x80, 69, 0 };
    Stream *midi;

    NEED(res2h_stream_open("/dev/audio/midi", OPEN_WRITE, &midi, 0) == OK);
    NEED(res2h_stream_write(midi, choose, sizeof choose, NULL, 0) == OK);
    NEED(res2h_stream_write(midi, play, sizeof play, NULL, 0) == OK);
    pause_ms(50);
    NEED(res2h_stream_write(midi, let_go, sizeof let_go, NULL, 0) == OK);
    NEED(res2h_stream_close(midi) == OK);
    return 0;
}

static int wrong_notes(void)
{
    B2hNotes *notes;
    Error e = ERROR_TOO_MANY_OPEN;

    /* Right after too_many: the place of one that was closed is free only a little later. */
    for (int i = 0; i < 1000 && (e = b2h_sound_notes_open(&notes)) == ERROR_TOO_MANY_OPEN; i++)
        pause_ms(1);
    NEED(e == OK);
    NEED(b2h_sound_notes_instrument(notes, (B2hInstrument)-1) == ERROR_BAD_REQUEST);
    NEED(b2h_sound_notes_instrument(notes, (B2hInstrument)(B2H_BEEP + 1)) == ERROR_BAD_REQUEST);
    NEED(b2h_sound_notes_play(notes, -1, 100) == ERROR_BAD_REQUEST);
    NEED(b2h_sound_notes_play(notes, 128, 100) == ERROR_BAD_REQUEST);
    NEED(b2h_sound_notes_play(notes, 60, 0) == ERROR_BAD_REQUEST);
    NEED(b2h_sound_notes_play(notes, 60, 128) == ERROR_BAD_REQUEST);
    NEED(b2h_sound_notes_let_go(notes, -1) == ERROR_BAD_REQUEST);
    NEED(b2h_sound_notes_let_go(notes, 128) == ERROR_BAD_REQUEST);
    NEED(b2h_sound_notes_play(notes, 0, 1) == OK && b2h_sound_notes_play(notes, 127, 127) == OK);
    NEED(b2h_sound_notes_let_go(notes, 0) == OK && b2h_sound_notes_let_go(notes, 127) == OK);
    b2h_sound_notes_close(notes);
    return 0;
}

/* ---- The volume ---- */

static int set_volume(void)
{
    int volume = -5;

    NEED(b2h_sound_set_volume(-1) == ERROR_BAD_REQUEST && b2h_sound_set_volume(101) == ERROR_BAD_REQUEST);
    NEED(b2h_sound_set_volume(0) == OK && b2h_sound_get_volume(&volume) == OK && volume == 0);
    NEED(b2h_sound_set_volume(100) == OK && b2h_sound_get_volume(&volume) == OK && volume == 100);
    NEED(b2h_sound_set_volume(30) == OK && b2h_sound_get_volume(&volume) == OK && volume == 30);
    NEED(b2h_sound_mute(true) == OK);
    return 0;
}

/* Back to how it was: path is the volume, in two digits. */
static int put_volume_back(const char *was)
{
    NEED(b2h_sound_mute(false) == OK);
    NEED(b2h_sound_set_volume((was[0] - '0') * 10 + was[1] - '0') == OK);
    return 0;
}

/* The letter, and what the letter needs. */
int main(int count, char **args)
{
    if (count < 2)
        return -1;

    int which = count > 2 ? args[2][0] - '0' : 0;

    switch (args[1][0]) {
    case 't': return tone(which);
    case 'w': return wrong_formats() + too_many();
    case 'x': return wrong_notes();
    case 'i': return write_interrupted();
    case 'n': return note(which);
    case 'r': return note_by_bytes(which);
    case 'b': NEED(b2h_sound_beep() == OK); return 0;
    case 'v': return set_volume();
    case 'V': return put_volume_back(args[2]);
    }
    return -1;
}
