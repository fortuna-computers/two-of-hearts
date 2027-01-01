/* base2h: samples, the volume and the beep. */
#include "sound.h"

#include <stdlib.h>
#include <string.h>

#include "sound-write.h"

#define DATA "/dev/audio/data"
#define MIDI "/dev/audio/midi"
#define SETTINGS "/dev/audio/settings"

#define HEADER_SIZE 44
#define UNTIL_CLOSE UINT32_MAX /* the largest size that a WAV can say */

struct B2hSound {
    Stream *stream;
};

/* ---- Samples ---- */

/* The low byte first. */
static void put_number(uint8_t *to, uint32_t number, int size)
{
    for (int i = 0; i < size; i++)
        to[i] = (uint8_t)(number >> 8 * i);
}

static void make_header(uint8_t header[HEADER_SIZE], int rate, int channels, int bits)
{
    unsigned frame = (unsigned)(channels * bits / 8);

    memcpy(header, "RIFF", 4);
    put_number(header + 4, UNTIL_CLOSE, 4);
    memcpy(header + 8, "WAVEfmt ", 8);
    put_number(header + 16, 16, 4); /* the format's size */
    put_number(header + 20, 1, 2);  /* samples as they are */
    put_number(header + 22, (uint32_t)channels, 2);
    put_number(header + 24, (uint32_t)rate, 4);
    put_number(header + 28, (uint32_t)rate * frame, 4);
    put_number(header + 32, frame, 2);
    put_number(header + 34, (uint32_t)bits, 2);
    memcpy(header + 36, "data", 4);
    put_number(header + 40, UNTIL_CLOSE, 4);
}

Error b2h_sound_open(int rate, int channels, int bits, B2hSound **sound)
{
    *sound = NULL;
    /* Here, since the header couldn't even say some of these. */
    if (rate < 8000 || rate > 48000 || channels < 1 || channels > 2 || (bits != 8 && bits != 16))
        return ERROR_SOUND_FORMAT;

    B2hSound *s = malloc(sizeof *s);

    if (!s)
        return ERROR_NO_MEMORY;

    Error e = res2h_stream_open(DATA, OPEN_WRITE, &s->stream, 0);

    if (e == OK) {
        uint8_t header[HEADER_SIZE];

        make_header(header, rate, channels, bits);
        e = sound_write_all(s->stream, header, sizeof header, 0); /* a new stream has room */
        if (e != OK)
            res2h_stream_close(s->stream);
    }
    if (e != OK) {
        free(s);
        return e;
    }
    *sound = s;
    return OK;
}

Error b2h_sound_write(B2hSound *sound, const void *samples, size_t size, uint32_t limit_ms)
{
    return sound_write_all(sound->stream, samples, size, limit_ms);
}

void b2h_sound_close(B2hSound *sound)
{
    if (!sound)
        return;
    res2h_stream_close(sound->stream);
    free(sound);
}

Handle *b2h_sound_handle(B2hSound *sound)
{
    return HANDLE(sound->stream);
}

/* ---- The volume ---- */

static Error open_settings(unsigned how, Database **db)
{
    return res2h_db_open(SETTINGS, how, db, NULL, 0);
}

/* Saves, with the first error. */
static Error close_settings(Database *db, Error error)
{
    Error closed = res2h_db_close(db);

    return error != OK ? error : closed;
}

Error b2h_sound_get_volume(int *volume)
{
    Database *db;
    int64_t value;
    Error e = open_settings(OPEN_READ, &db);

    if (e != OK)
        return e;
    e = res2h_db_get_int(db, "volume", &value);
    if (e == OK)
        *volume = (int)value;
    return close_settings(db, e);
}

Error b2h_sound_set_volume(int volume)
{
    Database *db;

    if (volume < 0 || volume > 100) /* the computer would take the nearest */
        return ERROR_BAD_REQUEST;

    Error e = open_settings(OPEN_WRITE, &db);

    if (e != OK)
        return e;
    return close_settings(db, res2h_db_set_int(db, "volume", volume));
}

Error b2h_sound_mute(bool mute)
{
    Database *db;
    Error e = open_settings(OPEN_WRITE, &db);

    if (e != OK)
        return e;
    return close_settings(db, res2h_db_set_bool(db, "mute", mute));
}

/* ---- The beep ---- */

Error b2h_sound_beep(void)
{
    /* Our bank, its instrument 0, and a note of it. */
    static const uint8_t bytes[] = { 0xb0, 0x00, 0x01, 0xc0, 0x00, 0x90, 0x51, 0x64 };
    Stream *notes;
    Error e = res2h_stream_open(MIDI, OPEN_WRITE, &notes, 0);

    if (e != OK)
        return e;
    /* Without waiting: the queue of a new stream is empty, and holds much more than this. */
    e = sound_write_all(notes, bytes, sizeof bytes, 0);

    Error closed = res2h_stream_close(notes);

    return e != OK ? e : closed;
}
