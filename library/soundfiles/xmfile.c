/* The XM reader: see xmfile.h. From Ace of Clubs' sdk/xm: libxm, the replayer, with what it lacks: loading a file, the
 * length, and seek. */
#include "xmfile.h"

#include <stdlib.h>
#include <string.h>

#include "source.h"
#include "xm-config.h"
#include "libxm-more.h"
#include "xm-repair.h"
#include "xm-sniff.h"

#define RATE         44100
#define MAX_BYTES    XM_REPAIR_MOST
#define MAX_SECONDS  3600       /* a song longer than this is refused */
#define SCAN_RATE    1000       /* the length and a seek go through the song at this rate */
#define BLOCK        256        /* frames mixed at a time */

struct XmFile {
    xm_context_t *song; /* all of it, in one piece of memory */
    uint32_t frames, position;
    float mixed[2 * BLOCK];
};

bool xmf_sniff(const void *header, size_t size)
{
    const uint8_t *h = header;

    return size >= XM_SNIFF_BYTES && !memcmp(h, "Extended Module: ", 17) && h[37] == 0x1a && h[58] == 0x04 &&
           h[59] == 0x01;
}

static void restart(xm_context_t *song, uint16_t rate)
{
    xm_reset_context(song);
    xm_set_sample_rate(song, rate);
    xm_set_max_loop_count(song, 1);
}

/* The song's length in frames at RATE, or 0 if it has none or doesn't end in MAX_SECONDS. Leaves it at the start. */
static uint32_t measure(xm_context_t *song)
{
    const uint64_t most = (uint64_t)MAX_SECONDS * SCAN_RATE;

    restart(song, SCAN_RATE);

    uint64_t count = xm_count_frames(song, most);

    restart(song, RATE);
    return count < most ? (uint32_t)(count * RATE / SCAN_RATE) : 0;
}

/* The file in memory from malloc, with the zeros after it that libxm needs. */
static Error load_bytes(Source *source, uint8_t **data, uint32_t *size)
{
    size_t got;

    if (source->size > MAX_BYTES)
        return ERROR_FILE_TOO_BIG;

    uint8_t *all = calloc(1, (size_t)source->size + XM_REPAIR_ROOM);

    if (!all)
        return ERROR_NO_MEMORY;

    Error e = source_read(source, 0, all, (size_t)source->size, &got);

    if (e != OK) {
        free(all);
        return e;
    }
    *data = all;
    *size = (uint32_t)got;
    return OK;
}

/* The song in libxm's own form, from the bytes of a file, which it doesn't need afterwards. */
static Error load_song(uint8_t *data, uint32_t size, xm_context_t **song)
{
    if (!xm_repair(data, &size))
        return ERROR_SOUND_FORMAT;

    xm_prescan_data_t *found = malloc(XM_PRESCAN_DATA_SIZE);
    char *room = NULL;
    Error e = found ? OK : ERROR_NO_MEMORY;

    if (e == OK && !xm_prescan_module((const char *)data, size, found))
        e = ERROR_SOUND_FORMAT;
    if (e == OK) {
        room = malloc(xm_size_for_context(found));
        if (!room)
            e = ERROR_NO_MEMORY;
    }
    if (e == OK)
        *song = xm_create_context(room, found, (const char *)data, size);
    free(found);
    return e;
}

static void fill_info(const XmFile *x, XmInfo *info)
{
    const char *name = xm_get_module_name(x->song);
    size_t length = strlen(name); /* at most 20: the title of the file, and a 0 */

    while (length && name[length - 1] == ' ')
        length--;
    *info = (XmInfo){ .rate = RATE, .channels = 2, .frames = x->frames,
                      .xm_channels = xm_get_number_of_channels(x->song) };
    memcpy(info->title, name, length);
}

/* What the two ways of opening share. Closes the source. */
static Error start(Source *source, XmFile **file, XmInfo *info)
{
    uint8_t *data = NULL;
    uint32_t size = 0;
    Error e = load_bytes(source, &data, &size);

    source_close(source);

    XmFile *x = NULL;

    if (e == OK) {
        x = calloc(1, sizeof *x);
        e = x ? load_song(data, size, &x->song) : ERROR_NO_MEMORY;
    }
    free(data);
    if (e == OK) {
        x->frames = measure(x->song);
        if (!x->frames)
            e = ERROR_SOUND_FORMAT;
    }
    if (e != OK) {
        xmf_close(x);
        return e;
    }
    if (info)
        fill_info(x, info);
    *file = x;
    return OK;
}

Error xmf_open(const char *path, XmFile **file, XmInfo *info)
{
    Source source;

    *file = NULL;

    Error e = source_open(&source, path);

    return e == OK ? start(&source, file, info) : e;
}

Error xmf_open_memory(const void *from, size_t size, XmFile **file, XmInfo *info)
{
    Source source;

    *file = NULL;
    if (!from)
        return ERROR_BAD_REQUEST;
    source_open_memory(&source, from, size);
    return start(&source, file, info);
}

static int16_t to_sample(float value)
{
    value *= 32767.f;
    if (value > 32767.f)
        return 32767;
    if (value < -32768.f)
        return -32768;
    return (int16_t)(value < 0 ? value - .5f : value + .5f);
}

Error xmf_read(XmFile *x, int16_t *to, size_t frames, size_t *got)
{
    *got = 0;
    if (!frames)
        return OK;

    uint32_t left = x->frames - x->position;
    size_t count = frames < left ? frames : left;

    if (!count)
        return ERROR_STREAM_END;
    for (size_t done = 0; done < count;) {
        size_t block = count - done < BLOCK ? count - done : BLOCK;

        xm_generate_samples(x->song, x->mixed, (uint16_t)block);
        for (size_t i = 0; i < 2 * block; i++)
            to[2 * done + i] = to_sample(x->mixed[i]);
        done += block;
    }
    x->position += (uint32_t)count;
    *got = count;
    return OK;
}

Error xmf_seek(XmFile *x, uint32_t frame)
{
    float lost[2];

    if (frame > x->frames)
        frame = x->frames;
    restart(x->song, SCAN_RATE);
    /* With the mixing, so that the notes that began before are where they should be. */
    for (uint64_t n = (uint64_t)frame * SCAN_RATE / RATE; n; n--)
        xm_generate_samples(x->song, lost, 1);
    xm_change_sample_rate(x->song, RATE);
    x->position = frame;
    return OK;
}

uint32_t xmf_tell(const XmFile *x)
{
    return x->position;
}

void xmf_close(XmFile *x)
{
    if (!x)
        return;
    free(x->song);
    free(x);
}
