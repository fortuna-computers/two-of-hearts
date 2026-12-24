// Tries widescreen signals on the monitor, in RGB332: timings of 960x540 and 848x480.
// Measures the sync lines of each on the Nano's own pins; then the BOOT button goes to the
// next signal.
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "driver/gpio.h"
#include "esp_clk_tree.h"
#include "esp_cpu.h"
#include "esp_err.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_ldo_regulator.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "soc/gpio_reg.h"

#include "picture.h"
#include "wiring.h"

#define BOOT_GPIO GPIO_NUM_35
#define MEASURE_US 1000000

typedef struct {
    const char *name;
    esp_lcd_rgb_timing_t timing;
    uint32_t apll_hz; // the clock the pixel clock is divided from; 0 for the fixed 160 MHz
} video_signal_t;

// Idle low makes a sync pulse positive. 160 MHz gives 3 and 4 a pixel clock that is only right
// on average, and they wobble on the Dell; 5 and 6 are the same pictures with an even one.
static const video_signal_t signals[] = {
    {.name = "960x540, near CVT, HSYNC negative",
     .timing = {.pclk_hz = 40000000,
                .h_res = 960, .hsync_front_porch = 32, .hsync_pulse_width = 96, .hsync_back_porch = 96,
                .v_res = 540, .vsync_front_porch = 3, .vsync_pulse_width = 5, .vsync_back_porch = 14,
                .flags = {.hsync_idle_low = 0, .vsync_idle_low = 1}}},
    {.name = "960x540, near CVT, both syncs positive",
     .timing = {.pclk_hz = 40000000,
                .h_res = 960, .hsync_front_porch = 32, .hsync_pulse_width = 96, .hsync_back_porch = 96,
                .v_res = 540, .vsync_front_porch = 3, .vsync_pulse_width = 5, .vsync_back_porch = 14,
                .flags = {.hsync_idle_low = 1, .vsync_idle_low = 1}}},
    {.name = "960x540, half of 1080p",
     .timing = {.pclk_hz = 37125000,
                .h_res = 960, .hsync_front_porch = 44, .hsync_pulse_width = 22, .hsync_back_porch = 74,
                .v_res = 540, .vsync_front_porch = 2, .vsync_pulse_width = 3, .vsync_back_porch = 17,
                .flags = {.hsync_idle_low = 1, .vsync_idle_low = 1}}},
    {.name = "848x480, VESA",
     .timing = {.pclk_hz = 33750000,
                .h_res = 848, .hsync_front_porch = 16, .hsync_pulse_width = 112, .hsync_back_porch = 112,
                .v_res = 480, .vsync_front_porch = 6, .vsync_pulse_width = 8, .vsync_back_porch = 23,
                .flags = {.hsync_idle_low = 1, .vsync_idle_low = 1}}},
    {.name = "960x540, half of 1080p, from the APLL",
     .timing = {.pclk_hz = 37125000,
                .h_res = 960, .hsync_front_porch = 44, .hsync_pulse_width = 22, .hsync_back_porch = 74,
                .v_res = 540, .vsync_front_porch = 2, .vsync_pulse_width = 3, .vsync_back_porch = 17,
                .flags = {.hsync_idle_low = 1, .vsync_idle_low = 1}},
     .apll_hz = 74250000},
    {.name = "848x480, at 32 MHz",
     .timing = {.pclk_hz = 32000000,
                .h_res = 848, .hsync_front_porch = 16, .hsync_pulse_width = 80, .hsync_back_porch = 88,
                .v_res = 480, .vsync_front_porch = 6, .vsync_pulse_width = 8, .vsync_back_porch = 23,
                .flags = {.hsync_idle_low = 1, .vsync_idle_low = 1}}},
};
#define SIGNAL_COUNT (sizeof(signals) / sizeof(signals[0]))

typedef struct {
    const char *name;
    gpio_num_t gpio;
    double want_hz, hz_margin;
    double want_high, high_margin; // percent of the time the line is high
    int level;
    uint32_t edges, high_samples;
} sync_line_t;

static esp_lcd_panel_handle_t panel;

static bool succeeded(esp_err_t err, const char *what)
{
    if (err != ESP_OK)
        printf("FAILED: %s: %s\n", what, esp_err_to_name(err));
    return err == ESP_OK;
}

static bool check(bool ok, const char *name, const char *what)
{
    if (!ok)
        printf("FAILED: %s %s\n", name, what);
    return ok;
}

static uint32_t h_total(const esp_lcd_rgb_timing_t *t)
{
    return t->h_res + t->hsync_front_porch + t->hsync_pulse_width + t->hsync_back_porch;
}

static uint32_t v_total(const esp_lcd_rgb_timing_t *t)
{
    return t->v_res + t->vsync_front_porch + t->vsync_pulse_width + t->vsync_back_porch;
}

// GPIO 47 and 48 (B1 and B0) take their supply from here.
static bool power_blue_pins(void)
{
    const esp_ldo_channel_config_t config = {.chan_id = 4, .voltage_mv = 3300};
    esp_ldo_channel_handle_t ldo;
    return succeeded(esp_ldo_acquire_channel(&config, &ldo), "LDO 4 at 3.3 V");
}

static bool set_apll(uint32_t want_hz)
{
    uint32_t hz = 0;
    if (!succeeded(esp_clk_tree_src_set_freq_hz(SOC_MOD_CLK_APLL, want_hz, &hz), "setting the APLL"))
        return false;
    printf("APLL: %lu Hz (want %lu)\n", (unsigned long)hz, (unsigned long)want_hz);
    return true;
}

static bool create_panel(const video_signal_t *signal)
{
    if (signal->apll_hz && !set_apll(signal->apll_hz))
        return false;

    esp_lcd_rgb_panel_config_t config = {
        .clk_src = signal->apll_hz ? LCD_CLK_SRC_APLL : LCD_CLK_SRC_PLL160M,
        .timings = signal->timing,
        .data_width = 8,
        // Only means 8 bits per pixel, sent unchanged: the driver has no RGB332.
        .in_color_format = LCD_COLOR_FMT_GRAY8,
        .num_fbs = 1,
        .hsync_gpio_num = HSYNC_GPIO,
        .vsync_gpio_num = VSYNC_GPIO,
        .de_gpio_num = GPIO_NUM_NC,
        .pclk_gpio_num = GPIO_NUM_NC,
        .disp_gpio_num = GPIO_NUM_NC,
        .flags.fb_in_psram = 1,
    };
    // route_colors() connects these: the driver can't send one bit to two pins.
    for (int i = 0; i < ESP_LCD_RGB_BUS_WIDTH_MAX; i++)
        config.data_gpio_nums[i] = GPIO_NUM_NC;

    return succeeded(esp_lcd_new_rgb_panel(&config, &panel), "creating the RGB panel") &&
           succeeded(esp_lcd_panel_reset(panel), "resetting the RGB panel") &&
           succeeded(esp_lcd_panel_init(panel), "starting the RGB panel");
}

static bool delete_panel(void)
{
    if (panel && !succeeded(esp_lcd_panel_del(panel), "deleting the RGB panel"))
        return false;
    panel = NULL;
    return true;
}

// Replaces the signal being sent, if any, by this one, with its picture.
static bool show_signal(int index)
{
    const esp_lcd_rgb_timing_t *t = &signals[index].timing;
    printf("signal %d: %s: %lu Hz; H %lu+%lu+%lu+%lu=%lu, V %lu+%lu+%lu+%lu=%lu\n",
           index + 1, signals[index].name, (unsigned long)t->pclk_hz,
           (unsigned long)t->h_res, (unsigned long)t->hsync_front_porch,
           (unsigned long)t->hsync_pulse_width, (unsigned long)t->hsync_back_porch,
           (unsigned long)h_total(t),
           (unsigned long)t->v_res, (unsigned long)t->vsync_front_porch,
           (unsigned long)t->vsync_pulse_width, (unsigned long)t->vsync_back_porch,
           (unsigned long)v_total(t));

    uint8_t *framebuffer;
    if (!delete_panel() || !create_panel(&signals[index]) ||
        !succeeded(esp_lcd_rgb_panel_get_frame_buffer(panel, 1, (void **)&framebuffer),
                   "getting the framebuffer"))
        return false;
    // A new panel's framebuffer is black.
    draw_picture(framebuffer, t->h_res, t->v_res, index + 1);
    // Given its own framebuffer, the driver copies nothing: it writes the cache to PSRAM.
    if (!succeeded(esp_lcd_panel_draw_bitmap(panel, 0, 0, t->h_res, t->v_res, framebuffer),
                   "drawing"))
        return false;
    // Creating a panel doesn't connect the colors.
    route_colors(picture_routing);
    return true;
}

static void sample(sync_line_t *line, uint32_t pins)
{
    int level = pins >> line->gpio & 1;
    line->edges += level && !line->level;
    line->high_samples += level;
    line->level = level;
}

static bool report(const sync_line_t *line, int number, uint32_t samples, int64_t us)
{
    double hz = line->edges * 1e6 / us;
    double high = 100.0 * line->high_samples / samples;
    printf("signal %d: %s: %.1f Hz (want %.1f), high %.2f%% (want %.2f%%)\n",
           number, line->name, hz, line->want_hz, high, line->want_high);
    bool ok = check(fabs(hz - line->want_hz) <= line->hz_margin, line->name, "frequency");
    return check(fabs(high - line->want_high) <= line->high_margin,
                 line->name, "high share (near 100% minus the wanted one: inverted)") && ok;
}

static double high_share(uint32_t pulse, uint32_t total, bool positive)
{
    double share = 100.0 * pulse / total;
    return positive ? share : 100 - share;
}

// Reads the pins back, so a wrong signal can be told from the monitor refusing a right one.
static bool measure_signal(int index)
{
    const esp_lcd_rgb_timing_t *t = &signals[index].timing;
    const double line_hz = (double)t->pclk_hz / h_total(t);
    sync_line_t hsync = {
        .name = "HSYNC", .gpio = HSYNC_GPIO,
        .want_hz = line_hz, .hz_margin = line_hz * 0.01,
        .want_high = high_share(t->hsync_pulse_width, h_total(t), t->flags.hsync_idle_low),
        .high_margin = 1,
    };
    sync_line_t vsync = {
        .name = "VSYNC", .gpio = VSYNC_GPIO,
        .want_hz = line_hz / v_total(t), .hz_margin = 1,
        .want_high = high_share(t->vsync_pulse_width, v_total(t), t->flags.vsync_idle_low),
        .high_margin = 0.2,
    };

    // The pins stay outputs; this only connects their input side too.
    ESP_ERROR_CHECK(gpio_input_enable(hsync.gpio));
    ESP_ERROR_CHECK(gpio_input_enable(vsync.gpio));
    vTaskDelay(pdMS_TO_TICKS(100));

    // Starting inside a pulse must not count as an edge.
    uint32_t pins = REG_READ(GPIO_IN_REG);
    hsync.level = pins >> hsync.gpio & 1;
    vsync.level = pins >> vsync.gpio & 1;
    // The shortest pulse, HSYNC of signal 3, lasts only 0.6 us, and a register read takes
    // about 0.3. So one read per sample, of GPIO 0 to 31 only, and the CPU's cycle counter
    // to know when to stop.
    const uint32_t cycles = MEASURE_US * (uint32_t)CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ;
    uint32_t samples = 0;
    int64_t start = esp_timer_get_time();
    uint32_t first_cycle = esp_cpu_get_cycle_count();
    do {
        pins = REG_READ(GPIO_IN_REG);
        sample(&hsync, pins);
        sample(&vsync, pins);
        samples++;
    } while (esp_cpu_get_cycle_count() - first_cycle < cycles);
    int64_t us = esp_timer_get_time() - start;

    printf("signal %d: %lu samples in %lld us\n", index + 1, (unsigned long)samples, us);
    bool ok = report(&hsync, index + 1, samples, us);
    return report(&vsync, index + 1, samples, us) && ok;
}

static bool check_signals(void)
{
    bool ok = true;
    for (int i = 0; i < SIGNAL_COUNT; i++)
        ok = show_signal(i) && measure_signal(i) && ok;
    return ok;
}

static void wait_for_boot_press(void)
{
    // Released first, so that holding the button changes the signal only once.
    for (int level = 0; level <= 1; level++) {
        while (gpio_get_level(BOOT_GPIO) == level)
            vTaskDelay(pdMS_TO_TICKS(20));
    }
}

void app_main(void)
{
    // Each step needs the one before; above all, no video on shorted lines.
    bool ok = power_blue_pins() && check_wiring() && check_signals();
    printf("RESULT: %s\n", ok ? "ok" : "failed");
    if (!ok)
        return;

    ESP_ERROR_CHECK(gpio_set_direction(BOOT_GPIO, GPIO_MODE_INPUT));
    ESP_ERROR_CHECK(gpio_set_pull_mode(BOOT_GPIO, GPIO_PULLUP_ONLY));
    for (int i = 0; show_signal(i); i = (i + 1) % SIGNAL_COUNT)
        wait_for_boot_press();
}
