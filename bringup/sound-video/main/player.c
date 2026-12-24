#include "player.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "sound.h"
#include "tones.h"

#define PLAYER_CORE 0 // the video's lookup has the other one
#define PLAYER_PRIORITY 10 // the main task, which reads the card, has 1
#define PLAYER_STACK 4096

#define CLOCK CLOCK_160M_UNEVEN // on widescreen the video holds the APLL
#define SKIPPED_BLOCKS 100 // of the recording, while the amplifier settles

static program_t program;
static volatile bool stopping;
static SemaphoreHandle_t ended;
static player_stats_t result; // the task's, until `ended`

// The recording's level, without its constant part.
typedef struct {
    int64_t sum, squares;
    int samples;
} level_t;

static void level_add(level_t *level, const frame_t *block)
{
    for (int i = 0; i < SOUND_BLOCK_FRAMES; i++) {
        const int32_t sample = block[i].left;
        level->sum += sample;
        level->squares += sample * sample;
    }
    level->samples += SOUND_BLOCK_FRAMES;
}

static double level_db(const level_t *level)
{
    if (!level->samples)
        return NAN;
    const double mean = (double)level->sum / level->samples;
    const double variance = (double)level->squares / level->samples - mean * mean;
    return 20 * log10(sqrt(fmax(variance, 1e-4)) / 32768);
}

static wave_t next_wave(int n)
{
    const double rate = sound_rate(CLOCK);
    return program == PLAY_TUNE ? wave_note(rate, &tune[n % tune_notes]) : wave_silence(rate, 1);
}

// False if the sound failed.
static bool play(int64_t *longest_us, level_t *level)
{
    static frame_t block[SOUND_BLOCK_FRAMES];
    int64_t last = esp_timer_get_time();
    int waves = 0;
    wave_t wave = next_wave(waves);
    for (int n = 0; !stopping; n++) {
        if (wave_ended(&wave))
            wave = next_wave(++waves);
        wave_fill(&wave, block);
        if (!sound_write(block))
            return false;
        const int64_t now = esp_timer_get_time();
        if (now - last > *longest_us)
            *longest_us = now - last;
        last = now;

        if (program != PLAY_SILENCE)
            continue;
        if (!sound_read(block))
            return false;
        if (n >= SKIPPED_BLOCKS)
            level_add(level, block);
    }
    return true;
}

static void player_task(void *arg)
{
    int64_t longest_us = 0;
    level_t level = {0};
    result = (player_stats_t){0};
    if (sound_resume()) {
        const sound_stats_t start = sound_stats();
        result.ok = play(&longest_us, &level);
        const sound_stats_t end = sound_stats();
        result.gaps = end.gaps;
        result.rate = (end.frames - start.frames) * 1e6 / (end.time_us - start.time_us);
        result.longest_ms = longest_us / 1e3;
        result.noise_db = level_db(&level);
    }
    xSemaphoreGive(ended);
    vTaskDelete(NULL);
}

bool player_start(program_t wanted)
{
    if (!ended && !(ended = xSemaphoreCreateBinary())) {
        printf("FAILED: no memory for the player's semaphore\n");
        return false;
    }
    // Every time, because the video or a pause may have come in between.
    if (!sound_set_clock(CLOCK))
        return false;
    program = wanted;
    stopping = false;
    sound_amplifier(true);
    if (xTaskCreatePinnedToCore(player_task, "player", PLAYER_STACK, NULL, PLAYER_PRIORITY, NULL,
                                PLAYER_CORE) != pdPASS) {
        sound_amplifier(false);
        printf("FAILED: no memory for the player task\n");
        return false;
    }
    return true;
}

player_stats_t player_stop(void)
{
    sound_amplifier(false); // the sound stops in the middle of a wave, which would click
    stopping = true;
    xSemaphoreTake(ended, portMAX_DELAY);
    return result;
}
