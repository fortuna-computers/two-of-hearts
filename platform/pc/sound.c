/* The emulator's sound, with the Nano's format. It plays by its own clock, so its pace is the
 * same with the PC's speakers (speaker.c), without them, and into a file. */
#include "devices/sound.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "log.h"
#include "pc.h"
#include "platform.h"
#include "tone.h"

#define RATE 48000
#define PIECE_SAMPLES 240
#define PIECE_US (PIECE_SAMPLES * UINT64_C(1000000) / RATE)
#define PIECES 6
#define STACK 8192

/* Covers all below, and is held during the events: a module never holds a lock of its own
 * during a call, so the two can't wait for each other. */
static Lock sound_lock;
static bool playing;
static unsigned volume;
static unsigned gaps; /* since the driver started */
static const int16_t *pieces[PIECES]; /* a ring; the oldest one is playing */
static unsigned oldest, held;
static Device *device;
static Thread *thread; /* NULL when it isn't running */
static Thread *stopper; /* waits for the thread to end, or NULL */

/* The time line: one slot of PIECE_US after another. It begins with the first piece. */
static bool running;
static uint64_t begin_us;
static uint64_t slots; /* that have ended. The end of each is computed from begin_us, so that
                        * errors don't add up */
static bool slot_has_piece; /* the present one, or else it is silent */

/* ---- The WAV file. All with the lock held ---- */

/* Letters without a NUL at the end. GCC 15 warns of them if not told. */
#define NOT_STRING __attribute__((nonstring))

/* As it is in the file: Linux's processors have the same byte order. */
typedef struct {
    NOT_STRING char riff[4];
    uint32_t riff_size; /* what follows it */
    NOT_STRING char wave_fmt[8];
    uint32_t format_size;
    uint16_t format, channels;
    uint32_t rate, bytes_per_second;
    uint16_t bytes_per_sample, bits;
    NOT_STRING char data[4];
    uint32_t data_size;
} WavHeader;
_Static_assert(sizeof(WavHeader) == 44, "the header has no gaps");

#define WAV_MAX INT32_MAX /* what every program reads */

static int file = -1;
static uint32_t file_size;  /* of the samples, in bytes */
static uint32_t saved_size; /* what the header says */

static bool write_header(void)
{
    WavHeader h = {
        .riff = "RIFF",
        .riff_size = sizeof h - 8 + file_size,
        .wave_fmt = "WAVEfmt ",
        .format_size = 16,
        .format = 1, /* plain samples */
        .channels = 1,
        .rate = RATE,
        .bytes_per_second = RATE * sizeof(int16_t),
        .bytes_per_sample = sizeof(int16_t),
        .bits = 16,
        .data = "data",
        .data_size = file_size,
    };

    saved_size = file_size;
    ssize_t n = pwrite(file, &h, sizeof h, 0);
    if (n >= 0 && n < (ssize_t)sizeof h)
        errno = ENOSPC;
    return n == sizeof h;
}

static void end_file(const char *reason)
{
    log_error("sound", "no more is written to the sound file: %s", reason);
    write_header(); /* what is there stays good, if this works */
    close(file);
    file = -1;
}

static void save_header(void)
{
    if (file >= 0 && saved_size != file_size && !write_header())
        end_file(strerror(errno));
}

static void write_samples(const int16_t *samples)
{
    const ssize_t size = PIECE_SAMPLES * sizeof *samples;

    if (file < 0)
        return;
    if (sizeof(WavHeader) + file_size + size > WAV_MAX) {
        end_file("it has 2 GB");
        return;
    }
    ssize_t n = pwrite(file, samples, size, sizeof(WavHeader) + (off_t)file_size);
    if (n != size) {
        end_file(n < 0 ? strerror(errno) : "the disk is full");
        return;
    }
    file_size += size;
    /* Once a second, so that it is a good file even after kill -9. */
    if (file_size - saved_size >= RATE * sizeof *samples)
        save_header();
}

void sound_init(const char *path)
{
    static bool ready; /* a test calls this again, while the thread uses the lock */

    if (!ready)
        lock_init(&sound_lock);
    ready = true;
    lock(&sound_lock);
    if (file >= 0)
        close(file);
    file = -1;
    file_size = 0;
    if (path) {
        file = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
        if (file < 0 || !write_header()) {
            fprintf(stderr, "cannot write %s: %s\n", path, strerror(errno));
            exit(1);
        }
    }
    unlock(&sound_lock);
}

/* ---- The time line. All with the lock held ---- */

static void put_out(const int16_t *samples)
{
    speaker_play(samples, PIECE_SAMPLES);
    write_samples(samples);
}

static void put_out_piece(const int16_t *piece)
{
    int16_t samples[PIECE_SAMPLES];

    for (unsigned i = 0; i < PIECE_SAMPLES; i++)
        samples[i] = (int16_t)(piece[i] * (int)volume / 100);
    put_out(samples);
}

static void begin_piece(void)
{
    slot_has_piece = true;
    put_out_piece(pieces[oldest]);
}

static void begin_gap(Device *d)
{
    static const int16_t silence[PIECE_SAMPLES];

    slot_has_piece = false;
    gaps++;
    put_out(silence);
    sound_gap_event(d, PIECE_SAMPLES);
}

static void finish_piece(Device *d)
{
    oldest = (oldest + 1) % PIECES;
    held--;
    sound_finished_event(d);
}

static void begin_time_line(uint64_t now_us)
{
    running = true;
    begin_us = now_us;
    slots = 0;
    slot_has_piece = false;
}

static uint64_t slot_end_us(void)
{
    return begin_us + (slots + 1) * PIECE_US;
}

/* Ends every slot whose time has come, and begins the next ones. */
static void advance(uint64_t now_us)
{
    bool late = now_us >= slot_end_us() + PIECE_US;

    while (now_us >= slot_end_us()) {
        slots++;
        if (slot_has_piece)
            finish_piece(device);
        if (held > 0) {
            begin_piece();
        } else if (late) {
            /* The module had no chance to deliver, so this isn't a gap: it gets a slot's time. */
            begin_time_line(now_us);
        } else {
            begin_gap(device);
        }
    }
}

static void run_sound(void *arg)
{
    (void)arg;
    lock(&sound_lock);
    while (!stopper) {
        uint32_t wait_ms = FOREVER;

        if (running) {
            uint64_t now_us = time_now_us();

            if (now_us >= slot_end_us()) {
                advance(now_us);
                continue;
            }
            wait_ms = (uint32_t)((slot_end_us() - now_us + 999) / 1000);
        }
        unlock(&sound_lock);
        thread_sleep(wait_ms);
        lock(&sound_lock);
    }
    thread = NULL;
    thread_wake(stopper);
    unlock(&sound_lock);
}

/* ---- The calls ---- */

static Error describe(Device *d, SoundInfo *info)
{
    (void)d;
    *info = (SoundInfo){ .rate = RATE, .channels = 1, .piece_samples = PIECE_SAMPLES,
                         .pieces = PIECES };
    return OK;
}

/* With the lock held. */
static void silence_all(void)
{
    playing = running = false;
    speaker_stop();
    save_header();
}

static Error set_playing(Device *d, bool wanted)
{
    lock(&sound_lock);
    if (wanted && !playing) {
        playing = true;
        speaker_start();
    } else if (!wanted && playing) {
        silence_all();
        while (held > 0)
            finish_piece(d);
    }
    unlock(&sound_lock);
    return OK;
}

static Error play(Device *d, const int16_t *piece)
{
    (void)d;
    lock(&sound_lock);
    bool good = playing && held < PIECES;
    if (good) {
        pieces[(oldest + held) % PIECES] = piece;
        held++;
        if (!running) {
            begin_time_line(time_now_us());
            begin_piece();
            if (thread) /* not yet, in the module's added_event() */
                thread_wake(thread);
        }
    }
    unlock(&sound_lock);
    return good ? OK : ERROR_BAD_REQUEST;
}

static Error set_volume(Device *d, unsigned wanted)
{
    (void)d;
    if (wanted > 100)
        return ERROR_BAD_REQUEST;
    lock(&sound_lock);
    volume = wanted;
    unlock(&sound_lock);
    return OK;
}

/* ---- The action tone ---- */

/* With the lock held, so the module's calls wait. Its time isn't the time line's: no piece ends and
 * nothing is a gap. */
static void play_tone(void)
{
    int16_t piece[PIECE_SAMPLES]; /* whole turns, so it can repeat */
    uint64_t next_us = time_now_us();

    tone_fill(piece, PIECE_SAMPLES);
    speaker_start();
    for (unsigned i = 0; i < TONE_MS * 1000 / PIECE_US; i++) {
        put_out_piece(piece);
        next_us += PIECE_US;
        for (uint64_t now_us; (now_us = time_now_us()) < next_us;)
            thread_sleep((uint32_t)((next_us - now_us + 999) / 1000));
    }
    silence_all();
}

static Error run_tone(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    lock(&sound_lock);
    bool free = !playing;
    if (free)
        play_tone();
    unlock(&sound_lock);
    if (free)
        return OK;
    snprintf(answer, size, "something is playing");
    return ERROR_BAD_REQUEST;
}

/* ---- Start and stop ---- */

static void stop(void)
{
    lock(&sound_lock);
    stopper = thread_self();
    if (thread)
        thread_wake(thread);
    while (thread) {
        unlock(&sound_lock);
        thread_sleep(FOREVER);
        lock(&sound_lock);
    }
    stopper = NULL;
    silence_all();
    held = 0; /* without events: the device goes away */
    unlock(&sound_lock);
}

static Error start(void)
{
    lock(&sound_lock);
    volume = 100;
    gaps = 0;
    unlock(&sound_lock);

    Device *d = device_add(&sound_driver.common, "PC sound", NULL);
    if (!d)
        return ERROR_NO_MEMORY;

    lock(&sound_lock);
    device = d;
    thread = thread_create("sound", run_sound, NULL, STACK, PRIORITY_HIGH);
    bool created = thread != NULL;
    unlock(&sound_lock);
    if (created)
        return OK;
    device_remove(d);
    stop(); /* the module may have begun to play */
    return ERROR_NO_MEMORY;
}

/* The module isn't told. */
static Error change_volume(const ValueData *data)
{
    return set_volume(NULL, (unsigned)data->unsigned_number);
}

static const Value values[] = {
    { "volume", VALUE_UNSIGNED, &volume, .max = 100, .change = change_volume,
      .help = "in percent, until the driver restarts" },
    { "playing", VALUE_BOOL, .where = &playing },
    { "gaps", VALUE_UNSIGNED, .where = &gaps, .normal_max = 100,
      .help = "times that a piece was missing, since the driver started" },
    { 0 },
};

static const Action actions[] = {
    { "tone", .run = run_tone, .help = "plays 1 kHz for half a second" },
    { 0 },
};

SoundDriver sound_driver = {
    .common = { .part = { .name = "sound", .lock = &sound_lock, .values = values,
                          .actions = actions },
                .type = "sound", .start = start, .stop = stop },
    .describe = describe,
    .set_playing = set_playing,
    .play = play,
    .set_volume = set_volume,
};
