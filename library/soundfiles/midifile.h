/* midifile, part of soundfiles.1: reads a MIDI file (.mid), or one in memory, message by message, each with its time.
 * It doesn't play: the program waits, and writes the messages to /dev/audio/midi.
 * Full description: doc/developer/soundfiles.md */
#ifndef MIDIFILE_H
#define MIDIFILE_H

#include <stddef.h>
#include <stdint.h>

#include "error.h"

/* The library exports what is declared from here on, and nothing else of its own. */
#pragma GCC visibility push(default)

typedef struct MidiFile MidiFile;

typedef struct {
    int tracks;
    uint32_t length_ms; /* to the last end of a track */
} MidiFileInfo;

typedef struct {
    uint32_t when_ms;     /* from the start of the song */
    const uint8_t *bytes; /* whole, with its first byte. Good until the next call */
    size_t size;
} MidiMessage;

/* info can be NULL. After an error *file is NULL. ERROR_SOUND_FORMAT: not a MIDI file, or a kind that isn't read.
 * ERROR_FILE_TOO_BIG: over 4 MB. */
Error midifile_open(const char *path, MidiFile **file, MidiFileInfo *info);

/* `from` isn't copied: it must stay until the close. */
Error midifile_open_memory(const void *from, size_t size, MidiFile **file, MidiFileInfo *info);

/* With none left: ERROR_STREAM_END. */
Error midifile_next(MidiFile *file, MidiMessage *message);

/* The next messages are those from `ms` on, after the ones that set the instruments, volumes and the like as they are
 * there. The notes that sound are the program's to silence. ERROR_NO_MEMORY: the file is as if just opened. */
Error midifile_seek(MidiFile *file, uint32_t ms);

void midifile_close(MidiFile *file); /* NULL does nothing */

#pragma GCC visibility pop

#endif
