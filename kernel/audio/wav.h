/* Reads the header of a WAV, byte by byte, however it is cut. It has no lock and takes no memory.
 * Full description: doc/internals/audio.md */
#ifndef AUDIO_WAV_H
#define AUDIO_WAV_H

#include <stddef.h>
#include <stdint.h>

#define WAV_RATE_MIN 8000
#define WAV_RATE_MAX 48000

typedef enum {
    WAV_HEADER,  /* it goes on */
    WAV_SAMPLES, /* it has ended: the next byte is of the first sample */
    WAV_WRONG,   /* not a WAV, or not one that we play */
} WavStatus;

typedef struct {
    WavStatus status;
    /* With WAV_SAMPLES: */
    unsigned rate, channels, bits; /* 8 or 16 bits */
    uint32_t size;                 /* bytes of the samples, as the file says */
    /* For wav.c only: */
    int part;          /* which part of the header this is */
    uint8_t bytes[26]; /* its first bytes */
    uint64_t at, end;  /* how many bytes of it came, and how many there are */
} WavReader;

void wav_init(WavReader *wav);

/* Takes bytes until the header ends or is wrong; *taken says how many. */
WavStatus wav_take(WavReader *wav, const uint8_t *bytes, size_t size, size_t *taken);

#endif
