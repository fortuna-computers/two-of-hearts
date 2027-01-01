/* The MOD reader: see mod.h. From Ace of Clubs' sdk/mod: micromod, the replayer, with what it lacks: loading a file,
 * the length, and seek.
 *
 * micromod.c is included, not compiled by itself: a seek steps its ticks with the static sequence_tick and tick_len,
 * without mixing. */
#include <micromod.c>

#include "mod.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "mod-sniff.h"
#include "source.h"

#define RATE       44100
#define MAX_BYTES  (4u << 20)
#define MAX_FRAMES ((uint32_t)RATE * 3600) /* a song longer than this is refused */

struct ModFile {
    uint8_t *data; /* NULL if the module is the caller's memory */
    uint32_t frames, position;
};

static int taken; /* micromod's state is global: one module at a time */

static bool take(void) { return !__atomic_exchange_n(&taken, 1, __ATOMIC_ACQUIRE); }
static void give_back(void) { __atomic_store_n(&taken, 0, __ATOMIC_RELEASE); }

/* Restarts the song and steps whole ticks while the next one still ends at or before `target` (the loop of
 * micromod_calculate_song_duration). Returns the frames of the ticks stepped; *ended: the song's end was reached. */
static uint32_t walk(uint32_t target, bool *ended)
{
    uint32_t position = 0;

    *ended = false;
    micromod_set_position(0);
    while (!*ended && (uint64_t)position + (uint64_t)tick_len <= target) {
        position += (uint32_t)tick_len;
        *ended = sequence_tick();
    }
    return position;
}

/* The bytes of the whole module that a header of MOD_HEADER_BYTES starts. */
static Error module_size(const uint8_t *header, size_t *size)
{
    long need = micromod_calculate_mod_file_len((signed char *)header);

    if (need < 0)
        return ERROR_SOUND_FORMAT;
    if ((unsigned long)need > MAX_BYTES)
        return ERROR_FILE_TOO_BIG;
    *size = (size_t)need;
    return OK;
}

bool mod_sniff(const void *header, size_t size)
{
    return size >= MOD_HEADER_BYTES && micromod_calculate_mod_file_len((signed char *)header) >= 0;
}

/* The file in memory from malloc, as long as its header says. */
static Error load(Source *source, uint8_t **data)
{
    uint8_t header[MOD_HEADER_BYTES];
    size_t got, size;
    Error e = source_read(source, 0, header, sizeof header, &got);

    if (e != OK)
        return e;
    if (got < sizeof header)
        return ERROR_SOUND_FORMAT;
    e = module_size(header, &size);
    if (e != OK)
        return e;

    uint8_t *all = malloc(size);

    if (!all)
        return ERROR_NO_MEMORY;
    e = source_read(source, 0, all, size, &got);

    /* Many modules found online lack the end of their last samples, which is then silent. Patterns can't be cut. */
    size_t patterns_end = MOD_HEADER_BYTES + (size_t)4 * calculate_num_channels((signed char *)header) * 64 *
                                                 calculate_num_patterns((signed char *)header);

    if (e == OK && got < patterns_end)
        e = ERROR_SOUND_FORMAT;
    if (e != OK) {
        free(all);
        return e;
    }
    memset(all + got, 0, size - got);
    *data = all;
    return OK;
}

/* What the two ways of opening share: starts the song of `module`, which is whole. `owned` is `module` if it is to be
 * freed, or NULL; it is freed here after an error. */
static Error start(const uint8_t *module, uint8_t *owned, ModFile **file, ModInfo *info)
{
    ModFile *m = calloc(1, sizeof *m);
    Error e = m ? OK : ERROR_NO_MEMORY;
    bool ended = false;

    /* micromod only reads the module. */
    if (e == OK && micromod_initialise((signed char *)module, RATE) < 0)
        e = ERROR_SOUND_FORMAT;
    if (e == OK) {
        m->frames = walk(MAX_FRAMES, &ended);
        if (!ended)
            e = ERROR_SOUND_FORMAT;
    }
    if (e != OK) {
        free(m);
        free(owned);
        return e;
    }
    micromod_set_position(0);
    m->data = owned;
    if (info) {
        char name[24];

        micromod_get_string(0, name);

        size_t length = strlen(name);

        while (length && name[length - 1] == ' ')
            length--;
        *info = (ModInfo){ .rate = RATE, .channels = 2, .frames = m->frames, .mod_channels = (int)num_channels };
        memcpy(info->title, name, length);
    }
    *file = m;
    return OK;
}

Error mod_open(const char *path, ModFile **file, ModInfo *info)
{
    *file = NULL;
    if (!take())
        return ERROR_IN_USE;

    Source source;
    uint8_t *data = NULL;
    Error e = source_open(&source, path);

    if (e == OK) {
        e = load(&source, &data);
        source_close(&source);
    }
    if (e == OK)
        e = start(data, data, file, info);
    if (e != OK)
        give_back();
    return e;
}

Error mod_open_memory(const void *from, size_t size, ModFile **file, ModInfo *info)
{
    *file = NULL;
    if (!from)
        return ERROR_BAD_REQUEST;
    if (!take())
        return ERROR_IN_USE;

    size_t need;
    Error e = size < MOD_HEADER_BYTES ? ERROR_SOUND_FORMAT : module_size(from, &need);

    if (e == OK && size < need)
        e = ERROR_SOUND_FORMAT;
    if (e == OK)
        e = start(from, NULL, file, info);
    if (e != OK)
        give_back();
    return e;
}

Error mod_read(ModFile *m, int16_t *to, size_t frames, size_t *got)
{
    *got = 0;
    if (!frames)
        return OK;

    uint32_t left = m->frames - m->position;
    size_t count = frames < left ? frames : left;

    if (!count)
        return ERROR_STREAM_END;
    memset(to, 0, count * 2 * sizeof *to); /* micromod adds into it */
    micromod_get_audio(to, (long)count);
    /* micromod puts channels hard left and right: a quarter of each side goes into the other, which is kinder on
     * headphones. */
    for (size_t i = 0; i < count; i++) {
        int left_in = to[2 * i], right_in = to[2 * i + 1];

        to[2 * i] = (int16_t)((3 * left_in + right_in) / 4);
        to[2 * i + 1] = (int16_t)((3 * right_in + left_in) / 4);
    }
    m->position += (uint32_t)count;
    *got = count;
    return OK;
}

Error mod_seek(ModFile *m, uint32_t frame)
{
    bool ended;
    uint32_t to = walk(frame < m->frames ? frame : m->frames, &ended);

    /* Again without mixing: with no buffer the samples and their loops go on, so a note that began earlier is in
     * phase. */
    micromod_set_position(0);
    micromod_get_audio(NULL, (long)to);
    m->position = to;
    return OK;
}

uint32_t mod_tell(const ModFile *m)
{
    return m->position;
}

void mod_close(ModFile *m)
{
    if (!m)
        return;
    free(m->data);
    free(m);
    give_back();
}
