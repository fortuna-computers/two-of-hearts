/* For Andre to try the sound of base2h: says what comes, and plays it. With a number as its argument, only that part.
 * In the end "all done" and 0, or what failed and 1. The volume and mute are put back. Also run by
 * test/user/library.py. */
#include <stdint.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"
#include "say.h"

#define RATE 24000
#define PIECE (RATE / 20) /* 50 ms */
#define MIDDLE_C 60

static void pause_ms(uint32_t ms)
{
    res2h_wait(NULL, 0, ms);
}

static bool worked(Error e, const char *what)
{
    if (e != OK)
        say("failed: %s: %s\n", what, res2h_error_text(e));
    return e == OK;
}

/* ---- The parts ---- */

static bool beep(void)
{
    say("A beep.\n");
    bool ok = worked(b2h_sound_beep(), "beep");

    pause_ms(600);
    return ok;
}

/* A triangle wave from 200 to 1,000 Hz in 1 s. In two channels the second is a fifth higher. */
static bool rising_tone(int channels)
{
    static int16_t samples[PIECE * 2];
    uint32_t phase[2] = { 0, 0 }; /* a period is all 32 bits */
    B2hSound *sound;

    say("A rising tone of samples, in %d channel(s).\n", channels);
    if (!worked(b2h_sound_open(RATE, channels, 16, &sound), "sound"))
        return false;

    Error e = OK;

    for (int i = 0; i < RATE && e == OK; i++) {
        uint32_t step = (uint32_t)(((uint64_t)(200 + 800 * i / RATE) << 32) / RATE);

        for (int c = 0; c < channels; c++) {
            uint32_t half = phase[c] < 0x80000000u ? phase[c] : ~phase[c];

            samples[(i % PIECE) * channels + c] = (int16_t)((int)(half >> 17) - 8192);
            phase[c] += c == 0 ? step : step + step / 2;
        }
        if (i % PIECE == PIECE - 1)
            e = b2h_sound_write(sound, samples, (size_t)PIECE * (size_t)channels * sizeof samples[0], FOREVER);
    }
    b2h_sound_close(sound);
    pause_ms(500);
    return worked(e, "write");
}

static bool tones(void)
{
    return rising_tone(1) && rising_tone(2);
}

static bool play(B2hNotes *notes, int note, uint32_t ms)
{
    if (!worked(b2h_sound_notes_play(notes, note, 100), "play"))
        return false;
    pause_ms(ms);
    return worked(b2h_sound_notes_let_go(notes, note), "let go");
}

static bool scale_of(B2hNotes *notes)
{
    static const int scale[] = { 0, 2, 4, 5, 7, 9, 11, 12 };

    for (size_t i = 0; i < sizeof scale / sizeof scale[0]; i++)
        if (!play(notes, MIDDLE_C + scale[i], 200))
            return false;
    return true;
}

static bool melody_of(B2hNotes *notes)
{
    static const struct {
        B2hInstrument instrument;
        const char *name;
    } players[] = { { B2H_PIANO, "piano" },     { B2H_CHURCH_ORGAN, "church organ" }, { B2H_FLUTE, "flute" },
                    { B2H_TRUMPET, "trumpet" }, { B2H_VIOLIN, "violin" },             { B2H_XYLOPHONE, "xylophone" } };
    static const int melody[] = { 4, 2, 0, 7 };

    for (size_t p = 0; p < sizeof players / sizeof players[0]; p++) {
        say("  %s\n", players[p].name);
        if (!worked(b2h_sound_notes_instrument(notes, players[p].instrument), "instrument"))
            return false;
        for (size_t i = 0; i < sizeof melody / sizeof melody[0]; i++)
            if (!play(notes, MIDDLE_C + melody[i], 180))
                return false;
        pause_ms(200);
    }
    return true;
}

static bool chord_of(B2hNotes *notes)
{
    static const int chord[] = { 0, 4, 7 };

    if (!worked(b2h_sound_notes_instrument(notes, B2H_CHURCH_ORGAN), "instrument"))
        return false;
    for (size_t i = 0; i < 3; i++)
        if (!worked(b2h_sound_notes_play(notes, MIDDLE_C + chord[i], 100), "play"))
            return false;
    pause_ms(1200);
    for (size_t i = 0; i < 3; i++)
        if (!worked(b2h_sound_notes_let_go(notes, MIDDLE_C + chord[i]), "let go"))
            return false;
    pause_ms(500);
    return true;
}

static bool with_notes(const char *what, bool (*part)(B2hNotes *))
{
    B2hNotes *notes;

    say("%s\n", what);
    if (!worked(b2h_sound_notes_open(&notes), "notes"))
        return false;

    bool ok = part(notes);

    pause_ms(300);
    b2h_sound_notes_close(notes);
    return ok;
}

static bool scale(void)
{
    return with_notes("A scale on the piano.", scale_of);
}

static bool melody(void)
{
    return with_notes("The same melody with 6 instruments.", melody_of);
}

static bool chord(void)
{
    return with_notes("A chord, let go after a while.", chord_of);
}

static bool loudness_of(B2hNotes *notes)
{
    static const int volumes[] = { 30, 50, 75, 100 };

    for (size_t i = 0; i < sizeof volumes / sizeof volumes[0]; i++) {
        say("  %d\n", volumes[i]);
        if (!worked(b2h_sound_set_volume(volumes[i]), "volume") || !play(notes, MIDDLE_C + 12, 400))
            return false;
        pause_ms(200);
    }
    return true;
}

static bool volume(void)
{
    int was;

    if (!worked(b2h_sound_get_volume(&was), "volume"))
        return false;

    bool ok = with_notes("The volume from 30 to 100.", loudness_of);

    return worked(b2h_sound_set_volume(was), "volume") && ok;
}

static bool muted_of(B2hNotes *notes)
{
    if (!worked(b2h_sound_mute(true), "mute"))
        return false;

    bool ok = play(notes, MIDDLE_C, 500);

    pause_ms(500);
    if (!worked(b2h_sound_mute(false), "mute"))
        return false;
    say("  and now it sounds again.\n");
    return ok && play(notes, MIDDLE_C, 500);
}

static bool mute(void)
{
    return with_notes("Mute: a note that isn't heard.", muted_of);
}

int main(int count, char **args)
{
    static bool (*const parts[])(void) = { beep, tones, scale, melody, chord, volume, mute };
    const int parts_count = (int)(sizeof parts / sizeof parts[0]);
    int only = count > 1 ? args[1][0] - '0' : 0;

    if (count > 1 && (only < 1 || only > parts_count || args[1][1])) {
        say("failed: the argument is a part, 1 to %d\n", parts_count);
        return 1;
    }
    for (int i = 0; i < parts_count; i++)
        if ((only == 0 || only == i + 1) && !parts[i]())
            return 1;
    say("all done\n");
    return 0;
}
