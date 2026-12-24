// Copies rectangles of 8-bit pixels with the 2D-DMA and fills them with the PPA while the
// 960x540 video runs: whether they come out right, how long they take, and how much copying
// the video stands, against the CPU's. Then the BOOT button changes the demos.
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_ldo_regulator.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "check.h"
#include "demo.h"
#include "load.h"
#include "picture.h"
#include "rect.h"
#include "video.h"
#include "wiring.h"

#define BOOT_GPIO GPIO_NUM_35
#define SIGNAL_US 100000
#define NOISE_SEED 1

// A palette entry is 0x0RGB, and lines[] goes from R3 to B0.
static const routing_t palette_routing = {11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0};

// All in PSRAM. `noise` is what the framebuffer shows during the measurements, so copying it
// there changes nothing on the screen.
static picture_t framebuffer, noise, scratch;

// GPIO 47 and 48 (B1 and B0) take their supply from here.
static bool power_blue_pins(void)
{
    const esp_ldo_channel_config_t config = {.chan_id = 4, .voltage_mv = 3300};
    esp_ldo_channel_handle_t ldo;
    esp_err_t err = esp_ldo_acquire_channel(&config, &ldo);
    if (err != ESP_OK)
        printf("FAILED: LDO 4 at 3.3 V: %s\n", esp_err_to_name(err));
    return err == ESP_OK;
}

static bool start_video(void)
{
    if (!(picture_alloc(&framebuffer, SCREEN_W, SCREEN_H) &&
          picture_alloc(&noise, SCREEN_W, SCREEN_H) && picture_alloc(&scratch, SCREEN_W, SCREEN_H)))
        return false;
    memset(framebuffer.pixels, 0, SCREEN_W * SCREEN_H);
    if (!video_start(framebuffer.pixels))
        return false;

    route_colors(palette_routing);
    for (int i = 0; i < ALL_LINES; i++)
        ESP_ERROR_CHECK(gpio_input_enable(lines[i].gpio));
    return true;
}

// With the whole screen in one color, of one line only: that line's pin must be high for the
// visible part of the frame, the others never, and none during the sync pulses.
// HSYNC lasts only 0.6 us, about two register reads, so the sync lines are read just before
// the colors: these may come after the pulse, but still in the 2 us of back porch, where they
// must be low too. An interrupt in between would break that.
static bool check_line(int lit)
{
    const double want_high = 100.0 * SCREEN_W * SCREEN_H / (LINE_TOTAL * FRAME_TOTAL);
    const uint64_t syncs[] = {1ULL << HSYNC_GPIO, 1ULL << VSYNC_GPIO};

    uint32_t samples = 0, sync_samples[2] = {0}, high_in_sync = 0;
    uint32_t high[COLOR_LINES] = {0};
    int64_t start = esp_timer_get_time();
    while (esp_timer_get_time() - start < SIGNAL_US) {
        portDISABLE_INTERRUPTS();
        uint64_t before = read_pins(), pins = read_pins();
        portENABLE_INTERRUPTS();
        bool in_sync = false;
        for (int s = 0; s < 2; s++) {
            bool active = before & syncs[s];
            sync_samples[s] += active;
            in_sync = in_sync || active;
        }
        samples++;
        for (int i = 0; i < COLOR_LINES; i++) {
            bool level = pins >> lines[i].gpio & 1;
            high[i] += level;
            high_in_sync += level && in_sync;
        }
    }

    double share = 100.0 * high[lit] / samples;
    bool ok = fabs(share - want_high) <= 2 && high_in_sync == 0 && sync_samples[0] > 0 &&
              sync_samples[1] > 0;
    for (int i = 0; i < COLOR_LINES; i++)
        ok = ok && (i == lit || high[i] == 0);

    printf("%s%s alone: high %.1f%% of %lu samples (%.1f%% wanted)", ok ? "" : "FAILED: ",
           lines[lit].name, share, (unsigned long)samples, want_high);
    if (!ok) {
        printf("; %lu samples in HSYNC, %lu in VSYNC, %lu times high there; other lines high:",
               (unsigned long)sync_samples[0], (unsigned long)sync_samples[1],
               (unsigned long)high_in_sync);
        for (int i = 0; i < COLOR_LINES; i++) {
            if (i != lit && high[i] > 0)
                printf(" %s", lines[i].name);
        }
    }
    printf("\n");
    return ok;
}

// The framebuffer is all 0, so entry 0 colors the whole screen.
static bool check_signal(void)
{
    uint16_t colors[PALETTE_SIZE] = {0};
    bool ok = true;
    for (int i = 0; i < COLOR_LINES; i++) {
        colors[0] = 1 << palette_routing[i];
        video_set_palette(colors);
        video_wait_frames(2);
        ok = check_line(i) && ok;
    }
    return ok;
}

static void show_noise(void)
{
    uint16_t colors[PALETTE_SIZE];
    make_system_palette(colors);
    picture_fill_with_noise(&noise, NOISE_SEED);
    picture_fill_with_noise(&framebuffer, NOISE_SEED);
    video_set_palette(colors);
}

typedef struct {
    int w, h, times;
} size_case_t;

static const size_case_t sizes[] = {
    {7, 14, 100}, {64, 64, 100}, {480, 270, 100}, {SCREEN_W, SCREEN_H, 10},
};
#define SIZE_COUNT (sizeof(sizes) / sizeof(sizes[0]))

// Another place each time, or the CPU would find small rectangles in the cache.
static rect_t timed_rect(const size_case_t *size, int turn)
{
    return (rect_t){turn * 97 % (SCREEN_W - size->w + 1), turn * 61 % (SCREEN_H - size->h + 1),
                    size->w, size->h};
}

static bool time_size(const size_case_t *size)
{
    int64_t dma_start = 0, dma = 0, cpu = 0, fill = 0;
    for (int i = 0; i < size->times; i++) {
        const rect_t r = timed_rect(size, i);
        int64_t t0 = esp_timer_get_time();
        if (!rect_start_dma(&noise, r.x, r.y, &scratch, r))
            return false;
        int64_t t1 = esp_timer_get_time();
        if (!rect_wait_dma())
            return false;
        dma_start += t1 - t0;
        dma += esp_timer_get_time() - t0;
    }
    for (int i = 0; i < size->times; i++) {
        const rect_t r = timed_rect(size, i);
        int64_t t0 = esp_timer_get_time();
        rect_copy_cpu(&noise, r.x, r.y, &scratch, r);
        cpu += esp_timer_get_time() - t0;
    }
    for (int i = 0; i < size->times; i++) {
        const rect_t r = timed_rect(size, i);
        int64_t t0 = esp_timer_get_time();
        if (!rect_fill(&scratch, r, 0x5A))
            return false;
        fill += esp_timer_get_time() - t0;
    }
    const double n = size->times, bytes = size->w * size->h * n;
    printf("time: %dx%d: DMA copy %.1f us (%.1f MB/s), of which %.1f to start; CPU copy %.1f us "
           "(%.1f MB/s); PPA fill %.1f us (%.1f MB/s)\n",
           size->w, size->h, dma / n, bytes / dma, dma_start / n, cpu / n, bytes / cpu, fill / n,
           bytes / fill);
    return true;
}

static bool time_rects(void)
{
    for (int i = 0; i < SIZE_COUNT; i++) {
        if (!time_size(&sizes[i]))
            return false;
    }
    return true;
}

static bool load_cpu(rect_t piece)
{
    return rect_copy_cpu(&noise, piece.x, piece.y, &framebuffer, piece);
}

static bool load_dma(rect_t piece)
{
    return rect_copy_dma(&noise, piece.x, piece.y, &framebuffer, piece);
}

static bool load_dma_burst128(rect_t piece)
{
    return rect_copy_dma_burst128(&noise, piece.x, piece.y, &framebuffer, piece);
}

// Not on the screen, or the noise there would be lost.
static bool load_fill(rect_t piece)
{
    return rect_fill(&scratch, piece, 0x5A);
}

typedef struct {
    char name;
    const char *what;
    load_operation_t operation; // NULL for no load
    int piece_w, piece_h;
    int load; // MB/s at most; the load's pauses make it about 10% less
    int seconds;
    bool sets_limit; // these come from the slowest load to the fastest
    bool required;
} case_t;

// A late buffer is rare, so the cases that matter most take a minute.
#define LONG_S 60
#define SHORT_S 10
static const case_t cases[] = {
    {'A', "no load", NULL, 0, 0, 0, SHORT_S, true, true},
    {'B', "CPU copy", load_cpu, 256, 16, 10, LONG_S, false, false},
    {'C', "DMA copy", load_dma, 256, 16, 5, SHORT_S, true, true},
    {'D', "DMA copy", load_dma, 256, 16, 10, LONG_S, true, true},
    {'E', "DMA copy", load_dma, 256, 16, 15, LONG_S, true, false},
    {'F', "DMA copy", load_dma, 256, 16, 20, LONG_S, true, false},
    {'G', "DMA copy", load_dma, 480, 270, 10, LONG_S, false, false},
    {'H', "DMA copy, bursts of 128", load_dma_burst128, 256, 16, 10, SHORT_S, false, false},
    {'I', "PPA fill", load_fill, 256, 16, 10, SHORT_S, false, false},
};
#define CASE_COUNT (sizeof(cases) / sizeof(cases[0]))

// Brings a shifted picture back.
static bool restart_video(void)
{
    if (!video_restart())
        return false;
    route_colors(palette_routing);
    return true;
}

// `load` gets the measured speed, in MB/s.
static bool run_case(const case_t *c, double *load)
{
    // The case before may have shifted the picture.
    if (!restart_video())
        return false;
    if (c->operation)
        load_start(c->operation, c->piece_w, c->piece_h, c->load);
    video_begin_measure();
    vTaskDelay(pdMS_TO_TICKS(c->seconds * 1000));
    *load = 0;
    bool load_ok = !c->operation || load_stop(load);
    video_stats_t stats = video_end_measure();

    printf("case %c: %s, %dx%d, %.1f MB/s, %d s: ", c->name, c->what, c->piece_w, c->piece_h,
           *load, c->seconds);
    return video_report(&stats) && load_ok;
}

static bool measure_load(void)
{
    bool ok = true, limit_found = false;
    const case_t *fastest = NULL;
    double copy_limit = 0;
    for (int i = 0; i < CASE_COUNT; i++) {
        double load = 0;
        bool passed = run_case(&cases[i], &load);
        ok = ok && (passed || !cases[i].required);
        if (!cases[i].sets_limit)
            continue;
        limit_found = limit_found || !passed;
        if (!limit_found) {
            fastest = &cases[i];
            copy_limit = load;
        }
    }
    if (fastest)
        printf("DMA copy limit: %.1f MB/s (case %c)\n", copy_limit, fastest->name);
    else
        printf("DMA copy limit: none, not even case %c passed\n", cases[0].name);
    return ok;
}

static bool boot_pressed(void)
{
    return gpio_get_level(BOOT_GPIO) == 0;
}

// The first round goes by itself, long enough for every demo to be measured.
#define FIRST_ROUND_US 7000000
static bool first_round = true;
static int64_t demo_start;

// Asked once per step of a demo. The button must be released first, so that holding it counts
// only once.
static bool boot_released;
static bool next_demo_wanted(void)
{
    if (first_round)
        return esp_timer_get_time() - demo_start > FIRST_ROUND_US;
    bool pressed = boot_pressed();
    boot_released = boot_released || !pressed;
    return boot_released && pressed;
}

static void show_demos(void)
{
    ESP_ERROR_CHECK(gpio_set_direction(BOOT_GPIO, GPIO_MODE_INPUT));
    ESP_ERROR_CHECK(gpio_set_pull_mode(BOOT_GPIO, GPIO_PULLUP_ONLY));
    if (!demo_init())
        return;
    for (int i = 0;; i = (i + 1) % DEMO_SCREENS) {
        boot_released = false;
        if (!restart_video())
            return;
        demo_start = esp_timer_get_time();
        if (!demo_run(i, &framebuffer, next_demo_wanted))
            return;
        first_round = first_round && i < DEMO_SCREENS - 1;
    }
}

void app_main(void)
{
    // Each step needs the one before; above all, no video on shorted lines.
    if (!(power_blue_pins() && check_wiring() && rect_init() && load_init() && start_video() &&
          check_signal())) {
        printf("RESULT: failed\n");
        return;
    }
    show_noise();
    // The rest comes even if one fails: every number is wanted.
    bool ok = check_rects();
    ok = time_rects() && ok;
    ok = measure_load() && ok;
    printf("RESULT: %s\n", ok ? "ok" : "failed");
    show_demos();
}
