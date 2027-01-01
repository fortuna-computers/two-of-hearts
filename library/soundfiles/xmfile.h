/* xmfile, part of soundfiles.1: plays a FastTracker 2 module (XM), or one in memory, into frames of 16-bit samples at
 * 44,100 Hz stereo. Full description: doc/developer/soundfiles.md
 *
 * A frame has one sample for each channel, the left one first. */
#ifndef XMFILE_H
#define XMFILE_H

#include <stddef.h>
#include <stdint.h>

#include "error.h"

/* The library exports what is declared from here on, and nothing else of its own. */
#pragma GCC visibility push(default)

typedef struct XmFile XmFile;

typedef struct {
    uint32_t rate;   /* always 44100 */
    int channels;    /* always 2: what xmf_read gives */
    uint32_t frames; /* within about 1 ms; once through, without the loop */
    int xm_channels; /* the module's own: 1 to 32, and up to 255 from newer programs */
    char title[21];  /* the song's name, trailing spaces cut */
} XmInfo;

/* info can be NULL. After an error *file is NULL. ERROR_SOUND_FORMAT: not an XM of version 1.04, its header wrong or cut
 * short, or a song over an hour. ERROR_FILE_TOO_BIG: over 8 MB. A file cut short after its header opens, with silence
 * for what is missing. Opening goes through the whole song, without sound, to find its length. */
Error xmf_open(const char *path, XmFile **file, XmInfo *info);

/* `from` is no longer needed after the return. */
Error xmf_open_memory(const void *from, size_t size, XmFile **file, XmInfo *info);

/* Up to `frames` frames into `to`; *got is how many. With none left, at the end of the song: ERROR_STREAM_END. */
Error xmf_read(XmFile *file, int16_t *to, size_t frames, size_t *got);

/* The next read begins at this frame, within about 1 ms of the song; past the end is the end. Takes longer the farther
 * the frame is. */
Error xmf_seek(XmFile *file, uint32_t frame);

/* The frame that the next read begins at. */
uint32_t xmf_tell(const XmFile *file);

void xmf_close(XmFile *file); /* NULL does nothing */

#pragma GCC visibility pop

#endif
