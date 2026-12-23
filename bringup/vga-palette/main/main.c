// Shows 12-bit colors through a palette of 256, looked up by the CPU, and measures what the
// lookup costs: with the framebuffer in PSRAM and in internal RAM, with a window that has its
// own palette, and with the other core loading the PSRAM. The BOOT button goes on from there:
// writing to flash, then the screens.
#include <math.h>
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

#include "flash.h"
#include "load.h"
#include "screens.h"
#include "video.h"
#include "wiring.h"

#define BOOT_GPIO GPIO_NUM_35
#define FRAMEBUFFER_SIZE (SCREEN_W * SCREEN_H)
#define CACHE_LINE 64
#define SIGNAL_US 100000

// A palette entry is 0x0RGB, and lines[] goes from R3 to B0.
static const routing_t palette_routing = {11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0};

static uint8_t *framebuffer; // in PSRAM
static uint8_t *internal_framebuffer; // NULL if it doesn't fit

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

// Whether the driver will find its two line buffers.
static bool line_buffers_fit(void)
{
    const size_t size = SCREEN_W * BUFFER_LINES * sizeof(uint16_t);
    void *buffers[2];
    for (int i = 0; i < 2; i++)
        buffers[i] = heap_caps_aligned_alloc(CACHE_LINE, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    bool fit = buffers[0] && buffers[1];
    for (int i = 0; i < 2; i++)
        heap_caps_free(buffers[i]);
    return fit;
}

// First of all, while the internal RAM still has a block this large.
static void allocate_internal_framebuffer(void)
{
    print_internal_ram("at the start");
    internal_framebuffer = heap_caps_aligned_alloc(CACHE_LINE, FRAMEBUFFER_SIZE,
                                                   MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (internal_framebuffer && !line_buffers_fit()) {
        heap_caps_free(internal_framebuffer);
        internal_framebuffer = NULL;
    }
    if (!internal_framebuffer)
        printf("no internal RAM for a framebuffer of %d bytes and two buffers of %d lines: the "
               "SRAM cases are skipped\n",
               FRAMEBUFFER_SIZE, BUFFER_LINES);
}

static bool start_video(void)
{
    framebuffer = heap_caps_aligned_alloc(CACHE_LINE, FRAMEBUFFER_SIZE, MALLOC_CAP_SPIRAM);
    if (!framebuffer) {
        printf("FAILED: no memory for the framebuffer\n");
        return false;
    }
    memset(framebuffer, 0, FRAMEBUFFER_SIZE);

    print_internal_ram("before the video");
    if (!video_start(framebuffer))
        return false;
    print_internal_ram("with the video");

    route_colors(palette_routing);
    for (int i = 0; i < ALL_LINES; i++)
        ESP_ERROR_CHECK(gpio_input_enable(lines[i].gpio));
    return true;
}

// With the whole screen in one color, of one line only: that line's pin must be high for the
// visible part of the frame, the others never, and none during the sync pulses.
static bool check_line(int lit)
{
    const double want_high = 100.0 * SCREEN_W * SCREEN_H / (LINE_TOTAL * FRAME_TOTAL);
    const uint64_t syncs[] = {1ULL << HSYNC_GPIO, 1ULL << VSYNC_GPIO};

    uint32_t samples = 0, sync_samples[2] = {0}, high_in_sync = 0;
    uint32_t high[COLOR_LINES] = {0};
    int64_t start = esp_timer_get_time();
    while (esp_timer_get_time() - start < SIGNAL_US) {
        uint64_t before = read_pins(), pins = read_pins(), after = read_pins();
        bool in_sync = false;
        for (int s = 0; s < 2; s++) {
            bool active = before & after & syncs[s];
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

// Xorshift: the P4's own generator takes many seconds for a whole screen.
static void fill_with_noise(uint8_t *fb)
{
    uint32_t noise = 1;
    for (int i = 0; i < FRAMEBUFFER_SIZE; i++) {
        noise ^= noise << 13;
        noise ^= noise >> 17;
        noise ^= noise << 5;
        fb[i] = noise;
    }
}

typedef struct {
    char name;
    bool internal; // where the framebuffer is
    bool window;
    int load; // MB/s at most
    int seconds;
    bool decides;
} case_t;

// The rule is that the video works from PSRAM while the other core copies at up to 20 MB/s
// (18 in fact, with the load's pauses). That case takes a minute, because a late buffer is
// rare. The others show the trend; nonstop copying is known to break the picture.
static const case_t cases[] = {
    {'A', false, false, 0, 10, false},  {'B', false, false, LOAD_NONSTOP, 10, false},
    {'C', false, true, 0, 10, false},   {'D', false, true, LOAD_NONSTOP, 10, false},
    {'E', true, false, 0, 10, false},   {'F', true, false, LOAD_NONSTOP, 10, false},
    {'G', false, false, 5, 10, false},  {'H', false, false, 10, 10, false},
    {'I', false, false, 20, 60, true},  {'J', false, false, 30, 10, false},
    {'K', false, false, 40, 10, false}, {'L', true, false, 5, 10, false},
    {'M', true, false, 10, 10, false},  {'N', true, false, 20, 10, false},
    {'O', true, false, 30, 10, false},  {'P', true, false, 40, 10, false},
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

static bool run_case(const case_t *c)
{
    // The case before may have shifted the picture.
    if (!restart_video())
        return false;
    // Static to spare the main task's small stack.
    static uint16_t colors[PALETTE_SIZE];
    make_hue_palette(colors);
    video_set_window(c->window ? colors : NULL);
    video_set_framebuffer(c->internal ? internal_framebuffer : framebuffer);

    if (c->load)
        load_start(c->load);
    video_begin_measure();
    vTaskDelay(pdMS_TO_TICKS(c->seconds * 1000));
    double load = c->load ? load_stop() : 0;
    video_stats_t stats = video_end_measure();

    printf("case %c: %s, %s, load %.0f MB/s, %d s: ", c->name, c->internal ? "SRAM" : "PSRAM",
           c->window ? "window" : "no window", load, c->seconds);
    return video_report(&stats);
}

// Random indexes, so that the lookup gains nothing from repeated colors.
static bool measure(void)
{
    uint16_t colors[PALETTE_SIZE];
    make_system_palette(colors);
    fill_with_noise(framebuffer);
    if (internal_framebuffer)
        fill_with_noise(internal_framebuffer);
    video_set_palette(colors);

    bool ok = true;
    for (int i = 0; i < CASE_COUNT; i++) {
        if (cases[i].internal && !internal_framebuffer)
            continue;
        bool passed = run_case(&cases[i]);
        ok = ok && (passed || !cases[i].decides);
    }
    video_set_window(NULL);
    video_set_framebuffer(framebuffer);
    return ok;
}

static bool boot_pressed(void)
{
    return gpio_get_level(BOOT_GPIO) == 0;
}

static void turn_palette(uint16_t colors[PALETTE_SIZE])
{
    uint16_t first = colors[0];
    memmove(&colors[0], &colors[1], (PALETTE_SIZE - 1) * sizeof(colors[0]));
    colors[PALETTE_SIZE - 1] = first;
}

static void draw_screen(const screen_t *screen, uint16_t colors[PALETTE_SIZE])
{
    printf("screen: %s\n", screen->name);
    // Black in between: the old picture means nothing in the new palette.
    memset(colors, 0, PALETTE_SIZE * sizeof(colors[0]));
    video_set_palette(colors);
    video_set_window(NULL);
    screen->draw(framebuffer);
    if (screen->make_window) {
        screen->make_window(colors);
        video_set_window(colors);
    }
    screen->make_palette(colors);
    video_set_palette(colors);
}

// Until BOOT is pressed; an animated screen turns its palette meanwhile.
static void wait_for_boot(uint16_t *animated_colors)
{
    // Released first, so that holding the button counts only once.
    bool released = false;
    while (!released || !boot_pressed()) {
        released = released || !boot_pressed();
        if (animated_colors) {
            turn_palette(animated_colors);
            video_set_palette(animated_colors); // waits for the next frame
        } else {
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }
}

// Writing to flash turns the cache off, and the video's interrupt with it. A record of what
// that does to the picture, not part of the result.
static void run_flash_case(void)
{
    uint16_t colors[PALETTE_SIZE];
    if (!restart_video())
        return;
    draw_screen(ramps_screen, colors);
    printf("flash: press BOOT to write to it\n");
    wait_for_boot(NULL);

    video_begin_measure();
    bool wrote = flash_exercise();
    video_stats_t stats = video_end_measure();
    if (!wrote)
        return;
    printf("flash: during the writes: ");
    video_report(&stats);

    video_begin_measure();
    vTaskDelay(pdMS_TO_TICKS(1000));
    stats = video_end_measure();
    printf("flash: the second after them: ");
    video_report(&stats);

    printf("flash: is the picture shifted? Press BOOT to restart the video\n");
    wait_for_boot(NULL);
    if (!restart_video())
        return;
    video_begin_measure();
    vTaskDelay(pdMS_TO_TICKS(1000));
    stats = video_end_measure();
    printf("flash: the second after the restart: ");
    video_report(&stats);
    printf("flash: is the picture back in place? Press BOOT for the screens\n");
    wait_for_boot(NULL);
}

static void show(const screen_t *screen)
{
    uint16_t colors[PALETTE_SIZE];
    draw_screen(screen, colors);
    wait_for_boot(screen->animated ? colors : NULL);
}

void app_main(void)
{
    allocate_internal_framebuffer();
    // Each step needs the one before; above all, no video on shorted lines.
    if (!(power_blue_pins() && check_wiring() && load_init() && start_video() &&
          check_signal())) {
        printf("RESULT: failed\n");
        return;
    }
    // The rest comes even if this fails: a glitch is worth seeing.
    printf("RESULT: %s\n", measure() ? "ok" : "failed");

    ESP_ERROR_CHECK(gpio_set_direction(BOOT_GPIO, GPIO_MODE_INPUT));
    ESP_ERROR_CHECK(gpio_set_pull_mode(BOOT_GPIO, GPIO_PULLUP_ONLY));
    run_flash_case();
    for (int i = 0;; i = (i + 1) % SCREEN_COUNT)
        show(&screens[i]);
}
