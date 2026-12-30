/* For the tests of audio: a speaker whose pieces end when the test says, and what was heard. */
#ifndef AUDIO_DRIVER_H
#define AUDIO_DRIVER_H

#include "audio-sound.h"
#include "devices/sound.h"

#define PIECE 240
#define HELD 4

static Lock speaker_lock; /* covers all below. Held during the events, as in the emulator's driver */
static Device *speaker;
static bool speaker_plays;
static const int16_t *held_pieces[HELD];
static unsigned held;
static atomic_uint volume, volume_changes, amplifier_changes;
static unsigned channels = 1; /* changes only while nothing plays */
static unsigned heard; /* so many of `samples` (audio-sound.h), the left ones, since listen_again */

static atomic_int unanswered_pieces; /* so many pieces get no answer */

static Error describe_speaker(Device *d, SoundInfo *info)
{
    (void)d;
    *info = (SoundInfo){ .rate = RATE, .channels = channels, .piece_samples = PIECE, .pieces = HELD };
    return OK;
}

/* With the lock. */
static void end_piece(Device *d, bool played)
{
    for (unsigned i = 0; played && i < PIECE && heard < SAMPLES_MAX; i++) {
        CHECK(channels == 1 || held_pieces[0][2 * i] == held_pieces[0][2 * i + 1]);
        samples[heard++] = held_pieces[0][i * channels];
    }
    held--;
    memmove(held_pieces, held_pieces + 1, held * sizeof held_pieces[0]);
    sound_finished_event(d);
}

static Error set_speaker_playing(Device *d, bool playing)
{
    lock(&speaker_lock);
    amplifier_changes += playing != speaker_plays;
    speaker_plays = playing;
    while (!playing && held > 0)
        end_piece(d, false);
    unlock(&speaker_lock);
    return OK;
}

static Error play_on_speaker(Device *d, const int16_t *piece)
{
    int left = atomic_load(&unanswered_pieces);
    (void)d;
    if (left > 0) {
        atomic_store(&unanswered_pieces, left - 1);
        return ERROR_NO_ANSWER;
    }
    lock(&speaker_lock);
    bool good = speaker_plays && held < HELD;
    if (good)
        held_pieces[held++] = piece;
    unlock(&speaker_lock);
    CHECK(good);
    return good ? OK : ERROR_BAD_REQUEST;
}

static Error set_speaker_volume(Device *d, unsigned to)
{
    (void)d;
    lock(&speaker_lock);
    volume = to;
    volume_changes++;
    unlock(&speaker_lock);
    return OK;
}

static Error start_speaker(void);
static void stop_speaker(void)
{
    lock(&speaker_lock);
    speaker = NULL;
    speaker_plays = false;
    held = 0;
    unlock(&speaker_lock);
}

static SoundDriver speaker_driver = {
    .common = { .part = { .name = "speaker" }, .type = "sound", .start = start_speaker,
                .stop = stop_speaker },
    .describe = describe_speaker,
    .set_playing = set_speaker_playing,
    .play = play_on_speaker,
    .set_volume = set_speaker_volume,
};
static Driver *const speaker_drivers[] = { &speaker_driver.common, NULL };

static Error start_speaker(void)
{
    Device *d = device_add(&speaker_driver.common, "speaker", NULL);

    lock(&speaker_lock);
    speaker = d;
    unlock(&speaker_lock);
    return d ? OK : ERROR_NO_MEMORY;
}

/* Somebody else who borrows the speaker, so that audio has none. */
static void nothing(Device *d) { (void)d; }
static void nothing_removed(Device *d, bool restarting) { (void)d, (void)restarting; }
static void nothing_gap(Device *d, unsigned n) { (void)d, (void)n; }

static SoundEvents borrower __attribute__((unused)) = {
    .common = { "sound", nothing, nothing_removed },
    .finished_event = nothing,
    .gap_event = nothing_gap,
    .volume_changed_event = nothing_gap,
};

static void make_speaker(void)
{
    lock_init(&speaker_lock);
    samples = mem_alloc(SAMPLES_MAX * sizeof *samples);
    CHECK(samples);
    if (!samples)
        test_end();
}

static inline void listen_again(void)
{
    lock(&speaker_lock);
    heard = 0;
    unlock(&speaker_lock);
}

static inline bool is_full(void)
{
    lock(&speaker_lock);
    bool full = held == HELD;
    unlock(&speaker_lock);
    return full;
}

static inline bool is_playing(void)
{
    lock(&speaker_lock);
    bool plays = speaker_plays;
    unlock(&speaker_lock);
    return plays;
}

/* The oldest one, if the speaker has as many as it can. */
static inline bool try_end_piece(void)
{
    lock(&speaker_lock);
    bool full = speaker && held == HELD;
    if (full)
        end_piece(speaker, true);
    unlock(&speaker_lock);
    return full;
}

static inline void end_pieces(unsigned count)
{
    while (count-- > 0) {
        WAIT_SOON(is_full());
        CHECK(try_end_piece());
    }
    WAIT_SOON(is_full());
}

/* Until the amplifier is off. Returns how many pieces ended. */
static inline unsigned end_all(void)
{
    unsigned count = 0;
    uint64_t start_us = time_now_us();

    WAIT_SOON(is_playing());
    while (is_playing() && time_now_us() - start_us < SOON_US)
        if (try_end_piece())
            count++;
        else
            thread_sleep(0);
    CHECK(!is_playing());
    return count;
}

/* From here on all is silence. */
static inline bool is_silent_from(unsigned from)
{
    return from < heard && loudest(from, heard) == 0;
}

#endif
