/* The device's folder, the thread that makes a piece of sound every few milliseconds, and the driver
 * that plays them. */
#include "audio/audio.h"

#include <string.h>

#include "audio/instruments.h"
#include "audio/mixer.h"
#include "audio/notes.h"
#include "audio/samples.h"
#include "devices/sound.h"
#include "kernel.h"
#include "log.h"
#include "module.h"
#include "part.h"
#include "platform_limits.h"
#include "resolver.h"
#include "resolver/folder.h"

#define SECOND_US UINT64_C(1000000)
#define SILENCE_US (2 * SECOND_US) /* until the amplifier goes off */
#define RETRY_US SECOND_US         /* a driver that refused something is left alone for this long */
#define LATE_US SECOND_US          /* without a driver: what is later than this isn't made up for */

Lock audio_lock;
static Device *device; /* the driver's, or NULL */
static unsigned devices_added;
static bool playing;
static unsigned gaps, busiest_us, limited;
static unsigned driver_volume; /* what `driven` has */

/* What the events share with the thread, since they may come in an interrupt. The lock of the driver may be
 * held then, so they take only this one. */
static IrqLock events_lock;
static Thread *thread;  /* NULL until the first open */
static Device *heard;   /* whose events count: it plays our pieces */
static unsigned free_pieces; /* that the driver doesn't hold */
static unsigned new_gaps;

/* The rest is the thread's own. */

static struct {
    SoundInfo info;
    int32_t *sum;    /* a piece, with one channel */
    int16_t *pieces; /* as many as the driver holds, since each stays untouched until it ended */
    unsigned next;   /* of them */
} output;
static Mixer mixer;

static Device *driven;     /* it plays, or NULL: then the pieces are thrown away, at the clock's pace */
static uint64_t clock_us;  /* when the next of those begins */
static unsigned tried;     /* devices_added at the last try */
static uint64_t retry_us;  /* when the same device may be tried again */
static Recovery recovery;

/* ---- The events of the driver ---- */

void audio_wake(void)
{
    irq_lock(&events_lock);
    Thread *t = thread;
    irq_unlock(&events_lock);
    if (t)
        thread_wake(t);
}

/* NULL: nobody's. */
static void hear(Device *d, unsigned pieces)
{
    irq_lock(&events_lock);
    heard = d;
    free_pieces = pieces;
    irq_unlock(&events_lock);
}

static void added_event(Device *d)
{
    lock(&audio_lock);
    if (!device) { /* a second speaker stays silent */
        device = d;
        devices_added++;
    }
    unlock(&audio_lock);
    audio_wake();
}

static void removed_event(Device *d, bool restarting)
{
    (void)restarting;
    lock(&audio_lock);
    if (device == d) {
        device = NULL;
        hear(NULL, 0);
    }
    unlock(&audio_lock);
    audio_wake();
}

static void finished_event(Device *d)
{
    irq_lock(&events_lock);
    bool ours = d == heard;
    if (ours)
        free_pieces++;
    irq_unlock(&events_lock);
    if (ours)
        audio_wake();
}

static void gap_event(Device *d, unsigned samples)
{
    (void)samples;
    irq_lock(&events_lock);
    if (d == heard)
        new_gaps++;
    irq_unlock(&events_lock);
}

static void volume_changed_event(Device *d, unsigned volume)
{
    lock(&audio_lock);
    if (d == device) {
        audio_volume_turned(volume);
        driver_volume = audio_volume; /* or it would be sent back, maybe after the next turn */
    }
    unlock(&audio_lock);
}

static SoundEvents events = {
    .common = { "sound", added_event, removed_event },
    .finished_event = finished_event,
    .gap_event = gap_event,
    .volume_changed_event = volume_changed_event,
};

/* ---- The pieces ---- */

static uint64_t piece_us(void)
{
    return output.info.piece_samples * SECOND_US / output.info.rate;
}

/* False: no memory, and all stays as it was. */
static bool prepare_output(const SoundInfo *info)
{
    if (output.sum && memcmp(info, &output.info, sizeof *info) == 0)
        return true;

    int32_t *sum = mem_alloc(info->piece_samples * sizeof *sum);
    int16_t *pieces = mem_alloc(info->pieces * info->piece_samples * info->channels * sizeof *pieces);
    if (!sum || !pieces) {
        mem_free(sum);
        mem_free(pieces);
        return false;
    }
    /* A driver that still had the old ones is gone: the same device has the same format. */
    mem_free(output.sum);
    mem_free(output.pieces);
    output.info = *info;
    output.sum = sum;
    output.pieces = pieces;
    output.next = 0;
    mixer_init(&mixer, info->rate);
    return true;
}

static int16_t *next_piece(void)
{
    return output.pieces + output.next * output.info.piece_samples * output.info.channels;
}

/* False: there is only silence in it. */
static bool make_piece(void)
{
    const unsigned count = output.info.piece_samples;
    uint64_t start_us = time_now_us();

    memset(output.sum, 0, count * sizeof *output.sum);
    bool any = samples_add(output.sum, count, output.info.rate);
    any |= notes_add(output.sum, count, output.info.rate);
    bool turned_down = mixer_make(&mixer, output.sum, count, output.info.channels, next_piece());
    unsigned us = (unsigned)(time_now_us() - start_us);

    irq_lock(&events_lock);
    unsigned more_gaps = new_gaps;
    new_gaps = 0;
    irq_unlock(&events_lock);
    lock(&audio_lock);
    gaps += more_gaps;
    limited += turned_down;
    if (us > busiest_us)
        busiest_us = us;
    unlock(&audio_lock);
    return any;
}

/* ---- The driver ---- */

/* The device that is there, or NULL. After the call: device_end. */
static Device *begin_call(void)
{
    lock(&audio_lock);
    Device *d = device;
    if (d && device_begin(d) != OK)
        d = NULL;
    unlock(&audio_lock);
    return d;
}

Error audio_describe_speaker(SoundInfo *info)
{
    Device *d = begin_call();

    if (!d)
        return ERROR_GONE;
    Error e = sound_describe(d, info);
    device_end(d);
    return e;
}

/* Between device_begin and device_end. If a button changes the volume meanwhile, driver_volume ends up
 * different from it, and the next piece sends it again. */
static Error send_volume(Device *d, bool always)
{
    lock(&audio_lock);
    unsigned volume = audio_loudness();
    bool same = volume == driver_volume;
    unlock(&audio_lock);
    if (same && !always)
        return OK;
    Error e = sound_set_volume(d, volume);
    lock(&audio_lock);
    driver_volume = volume;
    unlock(&audio_lock);
    return e;
}

/* From now on without it, until another comes, or this one again. */
static void leave_driver(Error e)
{
    hear(NULL, 0);
    driven = NULL;
    clock_us = time_now_us();
    if (e == ERROR_NO_ANSWER)
        driver_retry(&recovery, e); /* restarts it. The piece isn't tried again */
    else if (e != OK && e != ERROR_GONE)
        log_error("audio", "the driver doesn't play: %s", error_text(e));
    retry_us = time_now_us() + RETRY_US;
}

static bool can_start_driver(void)
{
    lock(&audio_lock);
    bool can = device && (devices_added != tried || time_now_us() >= retry_us);
    tried = devices_added;
    unlock(&audio_lock);
    return can;
}

/* Between device_begin and device_end. */
static Error begin_playing(Device *d)
{
    SoundInfo info;
    Error e = sound_describe(d, &info);

    if (e == OK && !prepare_output(&info))
        e = ERROR_NO_MEMORY;
    if (e == OK)
        e = send_volume(d, true);
    if (e == OK)
        e = sound_set_playing(d, false); /* it may still have pieces of who borrowed it, or ours */
    if (e != OK)
        return e;
    lock(&audio_lock);
    if (device == d) /* or else it has just gone */
        hear(d, info.pieces);
    unlock(&audio_lock);
    return sound_set_playing(d, true);
}

static void start_driver(void)
{
    Device *d = begin_call();

    if (!d)
        return;
    if (recovery.driver != d->driver)
        recovery = recovery_begin(d->driver);
    Error e = begin_playing(d);
    device_end(d);
    if (e == OK)
        driven = d;
    else
        leave_driver(e);
}

/* The amplifier goes off. */
static void stop_driver(void)
{
    if (!driven)
        return;
    hear(NULL, 0);
    Device *d = begin_call();
    Error e = d ? sound_set_playing(d, false) : ERROR_GONE;
    if (d)
        device_end(d);
    if (e == OK) /* the next sound needn't wait for retry_us */
        driven = NULL, retry_us = 0;
    else
        leave_driver(e);
}

static Error play_piece(void)
{
    Device *d = begin_call();

    if (!d)
        return ERROR_GONE;
    /* One that left and came back doesn't play yet. */
    Error e = d == driven ? send_volume(d, false) : ERROR_GONE;
    if (e == OK)
        e = sound_play(d, next_piece());
    if (e == OK)
        recovery = recovery_begin(d->driver); /* what comes from now on is another fault */
    device_end(d);
    return e;
}

/* The piece that make_piece made. */
static void hand_over(void)
{
    if (!driven)
        return;
    irq_lock(&events_lock);
    bool here = heard == driven;
    if (here)
        free_pieces--; /* before it can end */
    irq_unlock(&events_lock);
    Error e = here ? play_piece() : ERROR_GONE;
    if (e != OK) {
        leave_driver(e);
        return;
    }
    output.next = (output.next + 1) % output.info.pieces;
}

/* ---- The thread ---- */

/* Until the driver has room for one more piece. False: it is gone. */
static bool wait_for_driver(void)
{
    for (;;) {
        irq_lock(&events_lock);
        bool here = heard == driven, room = free_pieces > 0;
        irq_unlock(&events_lock);
        if (!here || room)
            return here;
        thread_sleep(FOREVER);
    }
}

/* The same without a driver, one piece after the other. False: there is a driver to try. */
static bool wait_for_clock(void)
{
    for (;;) {
        if (can_start_driver())
            return false;
        uint64_t now_us = time_now_us();
        if (now_us >= clock_us) {
            clock_us = now_us - clock_us > LATE_US ? now_us : clock_us + piece_us();
            return true;
        }
        thread_sleep((uint32_t)((clock_us - now_us + 999) / 1000));
    }
}

static void wait_for_turn(void)
{
    for (;;) {
        if (driven) {
            if (wait_for_driver())
                return;
            leave_driver(ERROR_GONE);
        } else {
            if (wait_for_clock())
                return;
            start_driver();
        }
    }
}

static void set_playing(bool now)
{
    lock(&audio_lock);
    playing = now;
    unlock(&audio_lock);
}

/* Messages without a note, such as the choice of an instrument, don't turn the speaker on. */
static void wait_for_sound(void)
{
    for (;;) {
        bool any = notes_take(output.info.rate);
        lock(&audio_lock);
        any |= samples_waiting();
        unlock(&audio_lock);
        if (any)
            return;
        thread_sleep(FOREVER);
    }
}

static void play_until_silence(void)
{
    uint64_t silent_us = 0;

    set_playing(true);
    clock_us = time_now_us();
    while (silent_us < SILENCE_US) {
        wait_for_turn();
        silent_us = make_piece() ? 0 : silent_us + piece_us();
        hand_over();
    }
    stop_driver();
    set_playing(false);
}

static void run_audio(void *arg)
{
    (void)arg;
    for (;;) {
        wait_for_sound();
        play_until_silence();
    }
}

/* With the lock, since an open and an action may come at once. */
static Error prepare_thread(void)
{
    /* Until a driver says what it wants. */
    static const SoundInfo no_driver = { .rate = 48000, .channels = 1, .piece_samples = 240,
                                         .pieces = 1 };

    if (thread)
        return OK;
    if ((!output.sum && !prepare_output(&no_driver)) || !samples_prepare() ||
        !notes_prepare())
        return ERROR_NO_MEMORY;
    Thread *new = thread_create("audio", run_audio, NULL, AUDIO_STACK_SIZE, PRIORITY_HIGH);
    irq_lock(&events_lock);
    thread = new;
    irq_unlock(&events_lock);
    return new ? OK : ERROR_NO_MEMORY;
}

/* At the first open or note, so that a computer without sound pays nothing for it. */
static Error start_thread(void)
{
    lock(&audio_lock);
    Error e = prepare_thread();
    unlock(&audio_lock);
    return e;
}

/* ---- /dev/audio ---- */

/* The streams are only to write. */
static const struct {
    const char *name;
    Details details;
    Error (*open)(Resource **resource);
} files[] = {
    { "data", { .type = RESOURCE_STREAM }, samples_open },
    { "midi", { .type = RESOURCE_STREAM }, notes_open },
    { "settings", { .type = RESOURCE_DATABASE }, audio_open_settings },
};
#define FILES (sizeof files / sizeof files[0])

/* The number of the file that the path begins with, and what comes after its name; or FILES. */
static size_t find_file(const char *path, const char **after)
{
    size_t length = strcspn(path, "/"), i = 0;

    while (i < FILES && (strlen(files[i].name) != length || memcmp(path, files[i].name, length) != 0))
        i++;
    *after = path + length;
    return i;
}

static Error list_folder(Resource *resource, const char *inside, Names *names)
{
    const char *after;
    Error e = OK;

    (void)resource;
    if (!*inside) {
        for (size_t i = 0; i < FILES && e == OK; i++)
            e = names_add(names, files[i].name, &files[i].details);
        return e;
    }
    return find_file(inside, &after) < FILES && !*after ? names_add(names, "type", NULL)
                                                        : ERROR_NOT_FOUND;
}

static Error get_in_folder(Resource *resource, const char *key, DbValue *value)
{
    const char *after;

    (void)resource;
    size_t file = find_file(key, &after);
    if (file == FILES)
        return ERROR_NOT_FOUND;
    if (!*after)
        return folder_get(&files[file].details, NULL, "", value);
    return strcmp(after, "/type") == 0 ? folder_get(&files[file].details, NULL, "type", value)
                                       : ERROR_NOT_FOUND;
}

static Error open_inside(void *instance, const char *inside, unsigned how, Resource **resource)
{
    static Resource folder = { .type = RESOURCE_FOLDER, .list = list_folder, .get = get_in_folder };
    const char *after;

    (void)instance;
    if (!*inside) {
        *resource = &folder;
        return how & OPEN_NEW ? ERROR_FILE_EXISTS : OK;
    }
    size_t file = find_file(inside, &after);
    if (file == FILES)
        return ERROR_FILE_NOT_FOUND;
    if (*after)
        return ERROR_FILE_NOT_FOLDER;
    if (how & OPEN_NEW)
        return ERROR_FILE_EXISTS;
    if (files[file].details.type == RESOURCE_DATABASE)
        return files[file].open(resource); /* a look at the volume needs no thread */
    if (!(how & OPEN_WRITE))
        return ERROR_NOT_SUPPORTED;
    Error e = start_thread();
    return e == OK ? files[file].open(resource) : e;
}

/* ---- The part ---- */

static const Value values[] = {
    { "volume", VALUE_UNSIGNED, &audio_volume, .max = 100, .change = audio_change_volume,
      .help = "/dev/audio/settings also saves it" },
    { "mute", VALUE_BOOL, &audio_mute, .change = audio_change_mute },
    { "streams", VALUE_UNSIGNED, &samples_streams, .help = "of samples, that programs have open" },
    { "notes", VALUE_UNSIGNED, &notes_sounding, .help = "that sound, those that fade included" },
    { "playing", VALUE_BOOL, &playing, .help = "something is heard, or was 2 seconds ago" },
    { "gaps", VALUE_UNSIGNED, &gaps, .normal_max = 100, .help = "times that a piece came too late" },
    { "busiest_us", VALUE_UNSIGNED, &busiest_us, .help = "the most time that a piece took to make" },
    { "limited", VALUE_UNSIGNED, &limited, .help = "pieces turned down, since all together was too loud" },
    { 0 },
};

static Error run_note(Part *p, const ValueData *arguments, char *answer, size_t size)
{
    (void)p, (void)answer, (void)size;
    Error e = start_thread();
    return e == OK ? notes_try((uint8_t)arguments[0].unsigned_number,
                               (uint8_t)arguments[1].unsigned_number,
                               (unsigned)arguments[2].unsigned_number)
                   : e;
}

static Error run_drum(Part *p, const ValueData *arguments, char *answer, size_t size)
{
    (void)p, (void)answer, (void)size;
    Error e = start_thread();
    return e == OK ? notes_try_drum((uint8_t)arguments[0].unsigned_number) : e;
}

static const Value note_arguments[] = {
    { "instrument", VALUE_UNSIGNED, .max = NOTES_BEEP },
    { "key", VALUE_UNSIGNED, .max = 127 },
    { "ms", VALUE_UNSIGNED, .min = 1, .max = 10000 },
    { 0 },
};

static const Value drum_arguments[] = {
    { "key", VALUE_UNSIGNED, .min = DRUM_FIRST, .max = DRUM_LAST },
    { 0 },
};

static const Action actions[] = {
    { "note", note_arguments, "plays an instrument of MIDI, from 0, or 128: the beep", .run = run_note },
    { "drum", drum_arguments, "plays a drum of MIDI", .run = run_drum },
    { 0 },
};

static Part part = { .name = "audio", .lock = &audio_lock, .values = values, .actions = actions };

void audio_init(void)
{
    lock_init(&audio_lock);
    irq_lock_init(&events_lock);
    part_register(&part);
    events_register(&events.common);
    audio_settings_init();
    if (!resolver_add("audio", open_inside, NULL))
        kernel_crash("no memory for /dev/audio");
}

MODULE(audio_init);
