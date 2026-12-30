// Makes a text picture line by line from a grid of characters, in the video's interrupt, at
// 960x540 and 800x600, and measures whether every line is ready in time, alone and with the other
// core copying PSRAM. Then the BOOT button changes the pages for the eye.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_ldo_regulator.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "checks.h"
#include "load.h"
#include "pages.h"
#include "text.h"
#include "video.h"
#include "wiring.h"

#define BOOT_GPIO GPIO_NUM_35
#define FRAMEBUFFER_SIZE (MAX_SCREEN_W * MAX_SCREEN_H)
#define CACHE_LINE 64

// A palette entry is 0x0RGB, and lines[] goes from R3 to B0.
static const routing_t palette_routing = {11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0};

static uint8_t *framebuffer; // in PSRAM

typedef enum { NO_TEXT, IN_INTERNAL, IN_PSRAM, PLACE_COUNT } place_t;
static text_memory_t memories[PLACE_COUNT];
static const char *const place_names[PLACE_COUNT] = {
    "picture", "text in internal RAM", "text in PSRAM",
};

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

static void print_internal_ram(const char *when)
{
    const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    printf("internal RAM %s: %u bytes free, largest block %u\n", when,
           (unsigned)heap_caps_get_free_size(caps),
           (unsigned)heap_caps_get_largest_free_block(caps));
}

static bool allocate(void)
{
    print_internal_ram("before the text");
    framebuffer = heap_caps_aligned_alloc(CACHE_LINE, FRAMEBUFFER_SIZE, MALLOC_CAP_SPIRAM);
    if (!framebuffer) {
        printf("FAILED: no memory for the framebuffer\n");
        return false;
    }
    memset(framebuffer, 0, FRAMEBUFFER_SIZE);
    return text_init() &&
           text_allocate(&memories[IN_INTERNAL], MAX_SCREEN_W, MAX_SCREEN_H,
                         MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) &&
           text_allocate(&memories[IN_PSRAM], MAX_SCREEN_W, MAX_SCREEN_H, MALLOC_CAP_SPIRAM);
}

static bool start_video(void)
{
    print_internal_ram("before the video");
    if (!video_start(&signals[WIDE_SIGNAL], framebuffer))
        return false;
    print_internal_ram("with the video");

    route_colors(palette_routing);
    for (int i = 0; i < ALL_LINES; i++)
        ESP_ERROR_CHECK(gpio_input_enable(lines[i].gpio));
    return true;
}

// Another signal, or the same one again, which brings a shifted picture back.
static bool restart_video(signal_id_t signal)
{
    if (!video_restart(&signals[signal]))
        return false;
    route_colors(palette_routing);
    return true;
}

static void open_text(text_t *text, signal_id_t signal, place_t place)
{
    const esp_lcd_rgb_timing_t *timing = &signals[signal].timing;
    text_open(text, &memories[place], timing->h_res, timing->v_res);
}

/* ---- The measurements ---- */

// Xorshift: the P4's own generator takes many seconds for a whole screen.
static uint32_t next_noise(void)
{
    static uint32_t noise = 1;
    noise ^= noise << 13;
    noise ^= noise >> 17;
    noise ^= noise << 5;
    return noise;
}

static void draw_noise(uint8_t *fb)
{
    for (int i = 0; i < FRAMEBUFFER_SIZE; i++)
        fb[i] = next_noise();
}

static void make_noise_palette(uint16_t colors[PALETTE_SIZE])
{
    for (int i = 0; i < PALETTE_SIZE; i++)
        colors[i] = next_noise() & 0xFFF;
}

// Every cell with any character and any two colors, so that nothing is gained from repetition.
static void write_noise(text_t *text)
{
    for (int row = 0; row < text->rows; row++) {
        for (int column = 0; column < text->columns; column++) {
            uint32_t noise = next_noise();
            text_put(text, column, row, text_character((noise >> 8) % text_shape_count()),
                     noise % TEXT_COLORS, noise / TEXT_COLORS % TEXT_COLORS);
        }
    }
    text->cursor_column = text->columns / 2;
    text->cursor_row = text->rows / 2;
    text->cursor_visible = true;
}

typedef struct {
    char name;
    signal_id_t signal;
    place_t place;
    int load; // MB/s at most; the load's pauses make it about 10% less
    int seconds;
    bool required;
} case_t;

// The cases with a load take a minute, because a late buffer is rare.
static const case_t cases[] = {
    {'A', WIDE_SIGNAL, NO_TEXT, 0, 10, false},
    {'B', WIDE_SIGNAL, IN_INTERNAL, 0, 10, true},
    {'C', WIDE_SIGNAL, IN_INTERNAL, 10, 60, true},
    {'D', WIDE_SIGNAL, IN_INTERNAL, 20, 60, false},
    {'E', WIDE_SIGNAL, IN_PSRAM, 0, 10, false},
    {'F', WIDE_SIGNAL, IN_PSRAM, 10, 60, false},
    {'G', VESA_SIGNAL, NO_TEXT, 0, 10, false},
    {'H', VESA_SIGNAL, IN_INTERNAL, 0, 10, true},
    {'I', VESA_SIGNAL, IN_INTERNAL, 20, 60, true},
    {'J', VESA_SIGNAL, IN_PSRAM, 20, 60, false},
};
#define CASE_COUNT (sizeof(cases) / sizeof(cases[0]))

static bool passed(const video_stats_t *stats)
{
    bool in_time = video_report(stats);
    return in_time && stats->lines_behind == 0;
}

static bool run_case(const case_t *c)
{
    static text_t text; // read by the interrupt also after this returns
    if (!restart_video(c->signal))
        return false;
    if (c->place != NO_TEXT) {
        open_text(&text, c->signal, c->place);
        write_noise(&text);
        video_show_text(&text);
    }

    if (c->load)
        load_start(c->load);
    video_begin_measure();
    vTaskDelay(pdMS_TO_TICKS(c->seconds * 1000));
    double load = c->load ? load_stop() : 0;
    video_stats_t stats = video_end_measure();

    printf("case %c: %s, %s, load %.1f MB/s, %d s: ", c->name, signals[c->signal].name,
           place_names[c->place], load, c->seconds);
    return passed(&stats);
}

static uint32_t checksum(void)
{
    uint32_t sum = 0;
    for (int i = 0; i < FRAMEBUFFER_SIZE; i++)
        sum = sum * 31 + framebuffer[i];
    return sum;
}

// From the picture to the text and back, many times.
static bool measure_changing(signal_id_t signal, int max_load)
{
    const int changes = 100, frames_each = 3;
    static text_t text;
    if (!restart_video(signal))
        return false;
    open_text(&text, signal, IN_INTERNAL);
    write_noise(&text);

    uint32_t before = checksum();
    load_start(max_load);
    video_begin_measure();
    for (int i = 0; i < changes; i++) {
        video_show_text(&text);
        video_wait_frames(frames_each);
        video_show_text(NULL);
        video_wait_frames(frames_each);
    }
    double load = load_stop();
    video_stats_t stats = video_end_measure();
    bool intact = checksum() == before;

    printf("changing %d times: %s, load %.1f MB/s, framebuffer %s: ", changes,
           signals[signal].name, load, intact ? "intact" : "CHANGED");
    return passed(&stats) && intact;
}

static bool measure(void)
{
    static uint16_t colors[PALETTE_SIZE];
    make_noise_palette(colors);
    draw_noise(framebuffer);
    video_set_palette(colors);

    bool ok = true;
    for (int i = 0; i < CASE_COUNT; i++)
        ok = (run_case(&cases[i]) || !cases[i].required) && ok;
    ok = measure_changing(WIDE_SIGNAL, 10) && ok;
    ok = measure_changing(VESA_SIGNAL, 20) && ok;
    print_internal_ram("after the measurements");
    return ok;
}

/* ---- The pages for the eye ---- */

typedef struct {
    const char *name;
    void (*draw)(text_t *text, const char *title);
    bool alternates; // with the picture
} page_t;

static const page_t pages[] = {
    {"a full page of text", draw_full_page, false},
    {"the 16x16 colors", draw_colors, false},
    {"the border", draw_edge, false},
    {"the picture and the text in turns", draw_full_page, true},
};
#define PAGE_COUNT (sizeof(pages) / sizeof(pages[0]))

// Until BOOT is pressed. With `alternating`, that text and the picture change places meanwhile.
static void wait_for_boot(const text_t *alternating)
{
    const int64_t turn_us = 2000000;
    int64_t last_change = esp_timer_get_time();
    bool text_shown = true;
    // Released first, so that holding the button counts only once.
    bool released = false;
    while (!released || gpio_get_level(BOOT_GPIO) != 0) {
        released = released || gpio_get_level(BOOT_GPIO) != 0;
        if (alternating && esp_timer_get_time() - last_change >= turn_us) {
            text_shown = !text_shown;
            video_show_text(text_shown ? alternating : NULL);
            last_change += turn_us;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

static bool show(const page_t *page, signal_id_t signal)
{
    static text_t text;
    static uint16_t colors[PALETTE_SIZE];
    char title[80];
    snprintf(title, sizeof(title), "Page %d of %d at %s: %s", (int)(page - pages) + 1,
             (int)PAGE_COUNT, signals[signal].name, page->name);
    printf("%s\n", title);

    // Black until the picture is drawn for the new size.
    memset(colors, 0, sizeof(colors));
    video_show_text(NULL);
    video_set_palette(colors);
    if (!restart_video(signal))
        return false;
    draw_ramps(framebuffer, signals[signal].timing.h_res, signals[signal].timing.v_res);
    open_text(&text, signal, IN_INTERNAL);
    page->draw(&text, title);
    video_show_text(&text);
    make_ramp_palette(colors);
    video_set_palette(colors);
    wait_for_boot(page->alternates ? &text : NULL);
    return true;
}

void app_main(void)
{
    // Each step needs the one before; above all, no video on shorted lines.
    if (!(power_blue_pins() && check_wiring() && allocate() &&
          check_lines(&memories[IN_INTERNAL]) && check_lines(&memories[IN_PSRAM]) &&
          load_init() && start_video() &&
          check_signal(&signals[WIDE_SIGNAL], palette_routing))) {
        printf("RESULT: failed\n");
        return;
    }
    // The pages come even if this fails: a glitch is worth seeing.
    printf("RESULT: %s\n", measure() ? "ok" : "failed");

    ESP_ERROR_CHECK(gpio_set_direction(BOOT_GPIO, GPIO_MODE_INPUT));
    ESP_ERROR_CHECK(gpio_set_pull_mode(BOOT_GPIO, GPIO_PULLUP_ONLY));
    for (int i = 0;; i = (i + 1) % (PAGE_COUNT * SIGNAL_COUNT)) {
        if (!show(&pages[i / SIGNAL_COUNT], i % SIGNAL_COUNT))
            return;
    }
}
