#include "audio/wav.h"

#include <stdbool.h>
#include <string.h>

enum {
    FILE_START, /* "RIFF", a size, "WAVE" */
    PART_START, /* a name and a size */
    FORMAT,     /* what follows "fmt " */
    SKIPPED,    /* what follows any other name */
};

#define FORMAT_SIZE 16
#define FORMAT_PLAIN 1
#define FORMAT_EXTENDED 0xfffe /* the real one comes later */
#define FORMAT_EXTENDED_SIZE 40

static uint32_t number_at(const uint8_t *bytes)
{
    return bytes[0] | (uint32_t)bytes[1] << 8 | (uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 24;
}

static unsigned short_at(const uint8_t *bytes)
{
    return bytes[0] | (unsigned)bytes[1] << 8;
}

static bool is_text(const uint8_t *bytes, const char *text)
{
    return memcmp(bytes, text, 4) == 0;
}

static void begin(WavReader *wav, int part, uint64_t size)
{
    wav->part = part;
    wav->at = 0;
    wav->end = size;
}

void wav_init(WavReader *wav)
{
    *wav = (WavReader){ .status = WAV_HEADER };
    begin(wav, FILE_START, 12);
}

/* These look at each field when its last byte came. False: it is wrong. */

static bool check_file_start(WavReader *wav)
{
    if (wav->at == 4)
        return is_text(wav->bytes, "RIFF");
    return wav->at != 12 || is_text(wav->bytes + 8, "WAVE");
}

static bool check_part_start(WavReader *wav)
{
    if (wav->at < 8)
        return true;

    uint64_t size = number_at(wav->bytes + 4);
    uint64_t padded = size + size % 2; /* the next part begins at an even place */

    if (is_text(wav->bytes, "data")) {
        wav->size = (uint32_t)size;
        wav->status = WAV_SAMPLES;
        return wav->rate != 0; /* the format came before */
    }
    if (is_text(wav->bytes, "fmt ")) {
        begin(wav, FORMAT, padded);
        return size >= FORMAT_SIZE;
    }
    begin(wav, SKIPPED, padded);
    return true;
}

static bool check_format(WavReader *wav)
{
    unsigned format = short_at(wav->bytes);

    switch (wav->at) {
    case 2:
        return format == FORMAT_PLAIN ||
               (format == FORMAT_EXTENDED && wav->end >= FORMAT_EXTENDED_SIZE);
    case 4:
        wav->channels = short_at(wav->bytes + 2);
        return wav->channels == 1 || wav->channels == 2;
    case 8:
        wav->rate = number_at(wav->bytes + 4);
        return wav->rate >= WAV_RATE_MIN && wav->rate <= WAV_RATE_MAX;
    case 16:
        wav->bits = short_at(wav->bytes + 14);
        return wav->bits == 8 || wav->bits == 16;
    case 26:
        return format != FORMAT_EXTENDED || short_at(wav->bytes + 24) == FORMAT_PLAIN;
    }
    return true;
}

static bool take_byte(WavReader *wav, uint8_t byte)
{
    if (wav->at < sizeof wav->bytes)
        wav->bytes[wav->at] = byte;
    wav->at++;
    switch (wav->part) {
    case FILE_START: return check_file_start(wav);
    case PART_START: return check_part_start(wav);
    case FORMAT: return check_format(wav);
    }
    return true;
}

WavStatus wav_take(WavReader *wav, const uint8_t *bytes, size_t size, size_t *taken)
{
    size_t i = 0;

    while (i < size && wav->status == WAV_HEADER) {
        if (!take_byte(wav, bytes[i++]))
            wav->status = WAV_WRONG;
        else if (wav->at == wav->end) /* also of an empty part */
            begin(wav, PART_START, 8);
    }
    *taken = i;
    return wav->status;
}
