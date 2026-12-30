/* The volume and mute, and the database /dev/audio/settings, which has them and what is playing. */
#include "settings.h"

#include <string.h>

#include "audio/audio.h"
#include "audio/notes.h"
#include "audio/samples.h"
#include "resolver.h"

#define VOLUME_KEY "audio/volume"
#define FIRST_VOLUME 70
#define LOUDEST 100

unsigned audio_volume = FIRST_VOLUME;
bool audio_mute;
static bool can_save; /* the settings are ready. With audio_lock */

static unsigned in_range(int64_t volume)
{
    return volume < 0 ? 0 : volume > LOUDEST ? LOUDEST : (unsigned)volume;
}

unsigned audio_loudness(void)
{
    return audio_mute ? 0 : audio_volume;
}

/* ---- Changing. With audio_lock ---- */

/* Under the lock, so that the last change is also the last one saved. */
static void keep_volume(unsigned volume)
{
    audio_volume = volume;
    if (can_save)
        settings_save_int(VOLUME_KEY, volume);
}

/* ---- The database ---- */

typedef enum { VOLUME, MUTE, RATE, CHANNELS, STREAMS, NOTES, KEYS } Key;

static const char *const keys[KEYS] = {
    [VOLUME] = "volume",     [MUTE] = "mute",       [RATE] = "rate",
    [CHANNELS] = "channels", [STREAMS] = "streams", [NOTES] = "notes",
};

/* KEYS: there is none with this name. */
static Key find_key(const char *name)
{
    int key = 0;

    while (key < KEYS && strcmp(keys[key], name) != 0)
        key++;
    return (Key)key;
}

/* Without a speaker its two keys aren't listed, or an open as text would fail for them. */
static Error list_settings(Resource *resource, const char *inside, Names *names)
{
    SoundInfo info;
    Error e = OK;

    (void)resource;
    if (*inside)
        return ERROR_NOT_FOUND;
    bool speaker = audio_describe_speaker(&info) == OK;
    for (int key = 0; key < KEYS && e == OK; key++)
        if (speaker || (key != RATE && key != CHANNELS))
            e = names_add(names, keys[key], NULL);
    return e;
}

static Error get_of_speaker(Key key, DbValue *value)
{
    SoundInfo info;
    Error e = audio_describe_speaker(&info);

    if (e == OK) {
        value->type = DB_INT;
        value->integer = key == RATE ? info.rate : info.channels;
    }
    return e;
}

static Error get_setting(Resource *resource, const char *name, DbValue *value)
{
    Key key = find_key(name);

    (void)resource;
    if (key == KEYS)
        return ERROR_NOT_FOUND;
    if (key == RATE || key == CHANNELS)
        return get_of_speaker(key, value);
    value->type = key == MUTE ? DB_BOOL : DB_INT;
    lock(&audio_lock);
    if (key == MUTE)
        value->boolean = audio_mute;
    else
        value->integer = key == VOLUME    ? audio_volume
                         : key == STREAMS ? samples_streams + notes_streams
                                          : notes_sounding;
    unlock(&audio_lock);
    return OK;
}

static Error check_change(const DbChange *change)
{
    Key key = find_key(change->key);

    if (key == KEYS)
        return ERROR_NOT_FOUND;
    if (key != VOLUME && key != MUTE)
        return ERROR_FILE_READ_ONLY;
    if (change->action != DB_SET)
        return ERROR_NOT_SUPPORTED;
    return change->value.type == (key == MUTE ? DB_BOOL : DB_INT) ? OK : ERROR_WRONG_TYPE;
}

static Error update_settings(Resource *resource, const DbChange *changes)
{
    (void)resource;
    for (const DbChange *c = changes; c->action; c++) {
        Error e = check_change(c);
        if (e != OK)
            return e;
    }
    lock(&audio_lock);
    for (const DbChange *c = changes; c->action; c++)
        if (find_key(c->key) == MUTE)
            audio_mute = c->value.boolean;
        else
            keep_volume(in_range(c->value.integer));
    unlock(&audio_lock);
    return OK;
}

static Resource settings = {
    .type = RESOURCE_DATABASE, .list = list_settings, .get = get_setting, .update = update_settings,
};

Error audio_open_settings(Resource **resource)
{
    *resource = &settings;
    return OK;
}

/* ---- Changes that don't come through the database, so who subscribed is told here ---- */

void audio_volume_turned(unsigned volume)
{
    keep_volume(in_range(volume));
    resolver_changed(&settings, keys[VOLUME]);
    if (audio_mute) {
        audio_mute = false;
        resolver_changed(&settings, keys[MUTE]);
    }
}

Error audio_change_volume(const ValueData *to)
{
    lock(&audio_lock);
    audio_volume = in_range((int64_t)to->unsigned_number);
    resolver_changed(&settings, keys[VOLUME]);
    unlock(&audio_lock);
    return OK;
}

Error audio_change_mute(const ValueData *to)
{
    lock(&audio_lock);
    audio_mute = to->boolean;
    resolver_changed(&settings, keys[MUTE]);
    unlock(&audio_lock);
    return OK;
}

/* ---- The start ---- */

static void settings_ready(void)
{
    /* It may wait for the card, so not with the lock. */
    unsigned volume = in_range(settings_int(VOLUME_KEY, FIRST_VOLUME));

    lock(&audio_lock);
    audio_volume = volume;
    can_save = true;
    unlock(&audio_lock);
}

void audio_settings_init(void)
{
    settings_register(settings_ready);
}
