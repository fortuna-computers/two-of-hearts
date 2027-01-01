/* Makes sound, in the way that the letter of its second argument says. Returns 0, or the line of the first
 * thing that wasn't as it should. */
#include "instrument.h"
#include "resources.h"

#define NEED(condition)      \
    do {                     \
        if (!(condition))    \
            return __LINE__; \
    } while (0)

/* The beep, by its bytes, as this program has no library: instrument 0 of our bank, and a note of it. */
static int beeps(Error expected)
{
    static const uint8_t bytes[] = { 0xb0, 0x00, 0x01, 0xc0, 0x00, 0x90, 0x51, 0x64 };
    Stream *notes;

    NEED(stream_open("/dev/audio/midi", OPEN_WRITE, &notes, 0) == expected);
    if (expected == OK)
        NEED(stream_write(notes, bytes, sizeof bytes, NULL, 0) == OK && stream_close(notes) == OK);
    return 0;
}

/* Hands over its own instrument, a sine, as number 5, and plays it until a while after it has said so. */
static int own_instrument(void)
{
    /* Held at the loudest, and gone at once. */
    static const Instrument sine = { .tune = TUNE_NONE,
                                     .half[0] = { .flags = { 1 | WAVE_HOLDS, 1 | WAVE_HOLDS },
                                                  .level = { 63, 0 },
                                                  .attack_decay = { 0x00, 0xf0 },
                                                  .sustain_release = { 0x0f, 0x0f } } };
    static const uint8_t note[] = { 0xc0, 5, 0x90, 69, 127 };
    uint8_t message[MIDI_INSTRUMENT_SIZE];
    Stream *notes;

    instrument_to_midi(MIDI_INSTRUMENT, 5, &sine, message);
    NEED(stream_open("/dev/audio/midi", OPEN_WRITE, &notes, 0) == OK);
    NEED(stream_write(notes, message, sizeof message, NULL, FOREVER) == OK);
    NEED(stream_write(notes, note, sizeof note, NULL, FOREVER) == OK);
    LOG("waiting");
    sleep_ms(500);
    return 0; /* left open */
}

int main(int argc, char **argv)
{
    if (argc < 2)
        return -1;
    switch (argv[1][0]) {
    case 'b': return beeps(OK);
    case 'f': return beeps(ERROR_TOO_MANY_OPEN);
    case 'i': return own_instrument();
    }
    return -1;
}
