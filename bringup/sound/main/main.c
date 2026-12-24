// Plays tones on the speaker from three clocks. The board's microphone and the codec's copy of its
// own output check them; then come the sounds for the ear, where BOOT goes to the next item.
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "sound.h"
#include "tones.h"

#define BOOT_GPIO GPIO_NUM_35

#define TEST_VOLUME 30
#define TEST_HZ 1000.0
#define RATE_SECONDS 10
#define MAX_RATE_ERROR 0.0005

// A recording: the first blocks are skipped, while the sound settles.
#define SKIPPED_BLOCKS 100
#define RECORDED_BLOCKS 200
#define RECORDING_SECONDS 1.6

// In dB.
#define MIN_RIGHT_OVER_SILENCE 40
#define MIN_LEFT_OVER_SILENCE 20
#define MIN_LEFT_FALL 15 // when the amplifier goes off
#define MAX_RIGHT_CHANGE 1

static const char *clock_names[CLOCK_COUNT] = {
    [CLOCK_APLL] = "APLL, 48000",
    [CLOCK_160M_UNEVEN] = "160 MHz, 48000",
    [CLOCK_160M_EVEN] = "160 MHz, 48077",
};

static double rate; // of the clock in use

// ---- Playing

static bool set_clock(sound_clock_t clock)
{
    rate = sound_rate(clock);
    return sound_set_clock(clock);
}

// How strong one frequency is in a recording (Goertzel's algorithm).
typedef struct {
    double coefficient, last, before;
} goertzel_t;

static goertzel_t goertzel(double hz)
{
    return (goertzel_t){.coefficient = 2 * cos(2 * M_PI * hz / rate)};
}

static void goertzel_add(goertzel_t *g, int16_t sample)
{
    const double now = sample + g->coefficient * g->last - g->before;
    g->before = g->last;
    g->last = now;
}

// In dB, 0 being the loudest sine that fits.
static double goertzel_level(const goertzel_t *g, int samples)
{
    const double power = g->last * g->last + g->before * g->before -
                         g->coefficient * g->last * g->before;
    const double peak = 2 * sqrt(fmax(power, 0)) / samples;
    return 20 * log10(fmax(peak, 0.01) / 32768);
}

typedef struct {
    double left, right; // dB
} levels_t;

static bool play_and_record(wave_t wave, levels_t *levels)
{
    static frame_t block[SOUND_BLOCK_FRAMES];
    goertzel_t left = goertzel(TEST_HZ), right = left;
    if (!sound_resume())
        return false;
    for (int n = 0; !wave_ended(&wave); n++) {
        wave_fill(&wave, block);
        if (!sound_write(block) || !sound_read(block))
            return false;
        if (n < SKIPPED_BLOCKS || n >= SKIPPED_BLOCKS + RECORDED_BLOCKS)
            continue;
        for (int i = 0; i < SOUND_BLOCK_FRAMES; i++) {
            goertzel_add(&left, block[i].left);
            goertzel_add(&right, block[i].right);
        }
    }
    levels->left = goertzel_level(&left, RECORDED_BLOCKS * SOUND_BLOCK_FRAMES);
    levels->right = goertzel_level(&right, RECORDED_BLOCKS * SOUND_BLOCK_FRAMES);
    return true;
}

// ---- The part without Andre

static bool no_gaps(void)
{
    const sound_stats_t stats = sound_stats();
    if (stats.gaps || stats.lost)
        printf("FAILED: %d gaps in the sound, %d in the recording\n", stats.gaps, stats.lost);
    return !stats.gaps && !stats.lost;
}

static bool test_rate(void)
{
    static frame_t block[SOUND_BLOCK_FRAMES];
    if (!sound_resume())
        return false;
    wave_t wave = wave_silence(rate, RATE_SECONDS);
    const sound_stats_t start = sound_stats();
    while (!wave_ended(&wave)) {
        wave_fill(&wave, block);
        if (!sound_write(block) || !sound_read(block))
            return false;
    }
    const sound_stats_t end = sound_stats();
    const double measured = (end.frames - start.frames) * 1e6 / (end.time_us - start.time_us);
    const double error = measured / rate - 1;
    printf("rate: %.2f samples/s, wanted %.2f (%+.4f%%), %d gaps\n", measured, rate, error * 100,
           end.gaps);
    const bool ok = fabs(error) <= MAX_RATE_ERROR && !end.gaps && !end.lost;
    if (!ok)
        printf("FAILED: wrong rate, or gaps\n");
    return ok;
}

static bool record(const char *what, bool tone, bool amplifier, levels_t *levels)
{
    sound_amplifier(amplifier);
    const wave_t wave = tone ? wave_tone(rate, TEST_HZ, RECORDING_SECONDS)
                             : wave_silence(rate, RECORDING_SECONDS);
    const bool ok = play_and_record(wave, levels) && no_gaps();
    sound_amplifier(false);
    if (ok)
        printf("%s: microphone %.1f dB, DAC %.1f dB\n", what, levels->left, levels->right);
    return ok;
}

static bool at_least(const char *what, double value, double limit)
{
    if (value < limit)
        printf("FAILED: %s: %.1f dB, at least %.1f wanted\n", what, value, limit);
    return value >= limit;
}

static bool test_tone(void)
{
    levels_t silence, tone, off;
    if (!(record("silence", false, true, &silence) && record("tone", true, true, &tone) &&
          record("tone, amplifier off", true, false, &off)))
        return false;
    bool ok = at_least("DAC, tone over silence", tone.right - silence.right,
                       MIN_RIGHT_OVER_SILENCE);
    ok = at_least("microphone, tone over silence", tone.left - silence.left,
                  MIN_LEFT_OVER_SILENCE) && ok;
    ok = at_least("microphone, fall without the amplifier", tone.left - off.left,
                  MIN_LEFT_FALL) && ok;
    ok = at_least("DAC, the same without the amplifier", -fabs(tone.right - off.right),
                  -MAX_RIGHT_CHANGE) && ok;
    return ok;
}

static bool run_tests(void)
{
    if (!sound_check_chip() || !sound_set_volume(TEST_VOLUME))
        return false;
    bool ok = true;
    for (sound_clock_t clock = 0; clock < CLOCK_COUNT; clock++) {
        printf("--- %s\n", clock_names[clock]);
        if (!set_clock(clock))
            return false;
        ok = test_rate() && ok;
        ok = test_tone() && ok;
    }
    return ok;
}

// ---- The part for Andre's ear

static SemaphoreHandle_t boot_pressed;

static void IRAM_ATTR on_boot(void *arg)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(boot_pressed, &woken);
    portYIELD_FROM_ISR(woken);
}

static void watch_boot(void)
{
    boot_pressed = xSemaphoreCreateBinary();
    ESP_ERROR_CHECK(boot_pressed ? ESP_OK : ESP_ERR_NO_MEM);
    const gpio_config_t config = {
        .pin_bit_mask = BIT64(BOOT_GPIO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_NEGEDGE,
    };
    ESP_ERROR_CHECK(gpio_config(&config));
    ESP_ERROR_CHECK(gpio_install_isr_service(0));
    ESP_ERROR_CHECK(gpio_isr_handler_add(BOOT_GPIO, on_boot, NULL));
}

// True if BOOT was pressed since the last time, or is within `wait`. One press counts once,
// however long it is held or its contacts bounce.
static bool next_wanted(TickType_t wait)
{
    if (xSemaphoreTake(boot_pressed, wait) != pdTRUE)
        return false;
    sound_amplifier(false); // the sound stops in the middle of a wave, which would click
    do
        vTaskDelay(pdMS_TO_TICKS(50));
    while (gpio_get_level(BOOT_GPIO) == 0);
    vTaskDelay(pdMS_TO_TICKS(50));
    xSemaphoreTake(boot_pressed, 0);
    return true;
}

// The functions below return false when the item is over: BOOT, or an error, already printed.

static bool play(wave_t wave)
{
    static frame_t block[SOUND_BLOCK_FRAMES];
    while (!wave_ended(&wave)) {
        wave_fill(&wave, block);
        if (!sound_write(block) || next_wanted(0))
            return false;
    }
    return true;
}

static bool play_silence(double seconds)
{
    return play(wave_silence(rate, seconds));
}

static bool play_volumes(void)
{
    for (int volume = 30; volume <= 100; volume += 10)
        if (!sound_set_volume(volume) || !play(wave_tone(rate, 1000, 1)))
            return false;
    return play_silence(2);
}

static bool play_sweep(void)
{
    return sound_set_volume(60) && play(wave_sweep(rate, 100, 10000, 10)) && play_silence(2);
}

static bool play_music(void)
{
    static const int tones[] = {440, 1000, 3000};
    for (int i = 0; i < sizeof(tones) / sizeof(tones[0]); i++)
        if (!play(wave_tone(rate, tones[i], 2)))
            return false;
    for (int i = 0; i < tune_notes; i++)
        if (!play(wave_note(rate, &tune[i])))
            return false;
    return true;
}

static bool play_clocks(void)
{
    // A to D, for a comparison without knowing which is which. One clock comes twice, as a control.
    static const sound_clock_t order[] = {CLOCK_160M_EVEN, CLOCK_160M_UNEVEN,
                                          CLOCK_160M_UNEVEN, CLOCK_APLL};
    if (!sound_set_volume(60))
        return false;
    for (int i = 0; i < sizeof(order) / sizeof(order[0]); i++) {
        printf("3%c\n", 'A' + i);
        // Changed every time, even to the same clock, so that the pauses tell nothing.
        sound_amplifier(false);
        if (!set_clock(order[i]) || !play_silence(1.5))
            return false;
        sound_amplifier(true);
        if (!play_silence(0.2) || !play_music() || !play_silence(0.2))
            return false;
    }
    sound_amplifier(false);
    return play_silence(3);
}

static bool switch_amplifier(void)
{
    sound_amplifier(false);
    if (!play_silence(2))
        return false;
    sound_amplifier(true);
    return play_silence(2);
}

static bool play_nothing(void)
{
    return play_silence(1);
}

static void play_for_the_ear(void)
{
    static bool (*const items[])(void) = {play_volumes, play_sweep, play_clocks, switch_amplifier,
                                          play_nothing};
    // A message of the driver could tell the clock.
    esp_log_level_set("*", ESP_LOG_NONE);
    watch_boot();
    printf("press BOOT to start, and for the next item\n");
    next_wanted(portMAX_DELAY);
    for (int i = 0;; i = (i + 1) % (sizeof(items) / sizeof(items[0]))) {
        printf("%d\n", i + 1);
        if (!set_clock(CLOCK_APLL) || !play_silence(0.2))
            continue;
        sound_amplifier(true);
        while (items[i]())
            ;
        sound_amplifier(false);
    }
}

void app_main(void)
{
    tones_init();
    const bool started = sound_start();
    const bool ok = started && run_tests();
    printf("RESULT: %s\n", ok ? "ok" : "failed");
    // It comes even if a test fails: the ear may tell why.
    if (started)
        play_for_the_ear();
}
