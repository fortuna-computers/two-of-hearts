/* audiofile, part of soundfiles.1: reads a WAV, MP3, MOD or XM file, or one in memory, without knowing which it is, as
 * frames of 16-bit samples. It is above wavfile.h, mp3.h, mod.h and xmfile.h, and what holds for each of them holds
 * here. Full description: doc/developer/soundfiles.md
 *
 * A frame has one sample for each channel, the left one first. A thread that calls these functions needs 32 KB of
 * stack, for the MP3 decoder. */
#ifndef AUDIOFILE_H
#define AUDIOFILE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"

/* The library exports what is declared from here on, and nothing else of its own. */
#pragma GCC visibility push(default)

typedef struct AudioFile AudioFile;

typedef enum { AUDIOFILE_WAV, AUDIOFILE_MP3, AUDIOFILE_MOD, AUDIOFILE_XM } AudioFileType;

typedef struct {
    AudioFileType type;
    uint32_t rate;
    int channels;        /* 1 or 2: what af_read gives */
    uint32_t frames;
    bool exact;          /* MP3: may be false; XM: always false, within about 1 ms */
    int file_bits;       /* WAV, otherwise 0 */
    bool file_float;
    int file_channels;   /* WAV and MP3, otherwise 0 */
    int kbps;            /* MP3, otherwise 0 */
    int module_channels; /* MOD and XM, otherwise 0 */
} AudioInfo;

/* The format is found by the first bytes, never by the name. info can be NULL. After an error *file is NULL.
 * ERROR_SOUND_FORMAT: none of the four (a .mid too: see midifile.h), or what the format's reader refuses. The other
 * errors are the reader's too, such as ERROR_IN_USE for a second MOD. */
Error af_open(const char *path, AudioFile **file, AudioInfo *info);

/* `from` isn't copied: it must stay until the close. */
Error af_open_memory(const void *from, size_t size, AudioFile **file, AudioInfo *info);

/* Up to `frames` frames into `to`; *got is how many. With none left: ERROR_STREAM_END. */
Error af_read(AudioFile *file, int16_t *to, size_t frames, size_t *got);

/* The next read begins at this frame, as near as the format allows; past the end is the end. */
Error af_seek(AudioFile *file, uint32_t frame);

/* The frame that the next read begins at. */
uint32_t af_tell(const AudioFile *file);

void af_close(AudioFile *file); /* NULL does nothing */

#pragma GCC visibility pop

#endif
