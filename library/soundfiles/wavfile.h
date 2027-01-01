/* wavfile, part of soundfiles.1: reads a WAV file, or a WAV in memory, as frames of 16-bit samples at the file's own
 * rate. Full description: doc/developer/soundfiles.md
 *
 * A frame has one sample for each channel, the left one first. */
#ifndef WAVFILE_H
#define WAVFILE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"

/* The library exports what is declared from here on, and nothing else of its own. */
#pragma GCC visibility push(default)

typedef struct WavFile WavFile;

typedef struct {
    uint32_t rate;       /* 8000 to 48000 */
    int channels;        /* 1 or 2: what wavfile_read gives */
    uint32_t frames;
    int file_bits;       /* 8, 16, 24 or 32 */
    bool file_float;
    int file_channels;
} WavInfo;

/* info can be NULL. After an error *file is NULL. ERROR_SOUND_FORMAT: not a WAV, a wrong one, or an encoding that
 * isn't read. */
Error wavfile_open(const char *path, WavFile **file, WavInfo *info);

/* `from` isn't copied: it must stay until the close. */
Error wavfile_open_memory(const void *from, size_t size, WavFile **file, WavInfo *info);

/* Up to `frames` frames into `to`; *got is how many. With none left: ERROR_STREAM_END. */
Error wavfile_read(WavFile *file, int16_t *to, size_t frames, size_t *got);

/* The next read begins at this frame; past the end is the end. */
Error wavfile_seek(WavFile *file, uint32_t frame);

/* The frame that the next read begins at. */
uint32_t wavfile_tell(const WavFile *file);

void wavfile_close(WavFile *file); /* NULL does nothing */

#pragma GCC visibility pop

#endif
