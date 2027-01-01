/* mod, part of soundfiles.1: plays a ProTracker module (MOD), or a module in memory, into frames of 16-bit samples at
 * 44,100 Hz stereo. Full description: doc/developer/soundfiles.md
 *
 * A frame has one sample for each channel, the left one first. A program can have only one module open at a time. */
#ifndef MOD_H
#define MOD_H

#include <stddef.h>
#include <stdint.h>

#include "error.h"

/* The library exports what is declared from here on, and nothing else of its own. */
#pragma GCC visibility push(default)

typedef struct ModFile ModFile;

typedef struct {
    uint32_t rate;    /* always 44100 */
    int channels;     /* always 2: what mod_read gives */
    uint32_t frames;  /* exact; once through, without the loop */
    int mod_channels; /* the module's own, 1 to 16 */
    char title[21];   /* the song's name, trailing spaces cut */
} ModInfo;

/* info can be NULL. After an error *file is NULL. ERROR_SOUND_FORMAT: not a module, patterns cut short, or a song over
 * an hour. ERROR_FILE_TOO_BIG: a module over 4 MB. ERROR_IN_USE: another one is open. A file whose samples are cut
 * short opens, with silence there. */
Error mod_open(const char *path, ModFile **file, ModInfo *info);

/* `from` isn't copied: it must stay until the close. Here samples cut short are ERROR_SOUND_FORMAT. */
Error mod_open_memory(const void *from, size_t size, ModFile **file, ModInfo *info);

/* Up to `frames` frames into `to`; *got is how many. With none left, at the end of the song: ERROR_STREAM_END. */
Error mod_read(ModFile *file, int16_t *to, size_t frames, size_t *got);

/* The next read begins at the start of the tick at or before this frame (a tick is usually 20 ms); past the end is the
 * end. */
Error mod_seek(ModFile *file, uint32_t frame);

/* The frame that the next read begins at. */
uint32_t mod_tell(const ModFile *file);

void mod_close(ModFile *file); /* NULL does nothing */

#pragma GCC visibility pop

#endif
