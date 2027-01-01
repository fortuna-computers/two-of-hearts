/* base2h: notes, as MIDI messages on channel 0: doc/internals/audio.md "MIDI messages". */
#include "sound.h"

#include <stdlib.h>

#include "sound-write.h"

#define MIDI "/dev/audio/midi"
#define MESSAGE_LIMIT_MS 1000 /* the queue is emptied every 5 ms */

struct B2hNotes {
    Stream *stream;
};

Error b2h_sound_notes_open(B2hNotes **notes)
{
    B2hNotes *n = malloc(sizeof *n);

    *notes = NULL;
    if (!n)
        return ERROR_NO_MEMORY;

    Error e = res2h_stream_open(MIDI, OPEN_WRITE, &n->stream, 0);

    if (e != OK) {
        free(n);
        return e;
    }
    *notes = n;
    return OK;
}

static Error send(B2hNotes *notes, const uint8_t *message, size_t size)
{
    return sound_write_all(notes->stream, message, size, MESSAGE_LIMIT_MS);
}

Error b2h_sound_notes_instrument(B2hNotes *notes, B2hInstrument instrument)
{
    if ((unsigned)instrument > B2H_BEEP)
        return ERROR_BAD_REQUEST;

    bool ours = instrument == B2H_BEEP; /* instrument 0 of our bank */
    const uint8_t message[] = { 0xb0, 0x00, ours, 0xc0, ours ? 0 : (uint8_t)instrument };

    return send(notes, message, sizeof message);
}

static bool is_note(int note)
{
    return note >= 0 && note <= 127;
}

Error b2h_sound_notes_play(B2hNotes *notes, int note, int strength)
{
    if (!is_note(note) || strength < 1 || strength > 127)
        return ERROR_BAD_REQUEST;

    const uint8_t message[] = { 0x90, (uint8_t)note, (uint8_t)strength };

    return send(notes, message, sizeof message);
}

Error b2h_sound_notes_let_go(B2hNotes *notes, int note)
{
    if (!is_note(note))
        return ERROR_BAD_REQUEST;

    const uint8_t message[] = { 0x80, (uint8_t)note, 0 };

    return send(notes, message, sizeof message);
}

void b2h_sound_notes_close(B2hNotes *notes)
{
    if (!notes)
        return;
    res2h_stream_close(notes->stream);
    free(notes);
}
