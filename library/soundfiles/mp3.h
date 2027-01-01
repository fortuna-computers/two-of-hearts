/* mp3, part of soundfiles.1: reads an MP3 file, or an MP3 in memory, as frames of 16-bit samples at the file's own
 * rate. Full description: doc/developer/soundfiles.md
 *
 * A frame has one sample for each channel, the left one first. A thread that calls these functions needs 32 KB of
 * stack: the decoder takes about 18. */
#ifndef MP3_H
#define MP3_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"

/* The library exports what is declared from here on, and nothing else of its own. */
#pragma GCC visibility push(default)

typedef struct Mp3File Mp3File;

typedef struct {
    uint32_t rate;   /* 8000 to 48000 */
    int channels;    /* 1 or 2 */
    uint32_t frames; /* only an estimate if `exact` is false */
    int kbps;        /* the average; of the first frame if the file doesn't say */
    bool vbr, exact;
} Mp3Info;

/* info can be NULL. After an error *file is NULL. ERROR_SOUND_FORMAT: no frame of an MP3 in the first 64 KB after
 * the tags. */
Error mp3_open(const char *path, Mp3File **file, Mp3Info *info);

/* `from` isn't copied: it must stay until the close. */
Error mp3_open_memory(const void *from, size_t size, Mp3File **file, Mp3Info *info);

/* Up to `frames` frames into `to`; *got is how many. With none left: ERROR_STREAM_END. */
Error mp3_read(Mp3File *file, int16_t *to, size_t frames, size_t *got);

/* The next read begins at about this frame; past the end is the end. */
Error mp3_seek(Mp3File *file, uint32_t frame);

/* The frame that the next read begins at. */
uint32_t mp3_tell(const Mp3File *file);

void mp3_close(Mp3File *file); /* NULL does nothing */

#pragma GCC visibility pop

#endif
