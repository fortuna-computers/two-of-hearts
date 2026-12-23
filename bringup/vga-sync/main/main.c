// Sends the sync signals of 800x600 at 60 Hz to the VGA connector, with no colors,
// and measures them on the Nano's own pins.
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define HSYNC_GPIO GPIO_NUM_5
#define VSYNC_GPIO GPIO_NUM_4
#define MEASURE_US 1000000

// VESA 800x600 at 60 Hz. Idle low makes both sync pulses positive.
static const esp_lcd_rgb_timing_t timing = {
    .pclk_hz = 40000000,
    .h_res = 800,
    .hsync_front_porch = 40,
    .hsync_pulse_width = 128,
    .hsync_back_porch = 88,
    .v_res = 600,
    .vsync_front_porch = 1,
    .vsync_pulse_width = 4,
    .vsync_back_porch = 23,
    .flags = {.hsync_idle_low = 1, .vsync_idle_low = 1},
};

typedef struct {
    const char *name;
    gpio_num_t gpio;
    double want_hz, hz_margin;
    double want_high, high_margin; // percent of the time the line is high
    int level;
    uint32_t edges, high_samples;
} sync_line_t;

static bool check(bool ok, const char *name, const char *what)
{
    if (!ok)
        printf("FAILED: %s %s\n", name, what);
    return ok;
}

static esp_err_t start_signal(void)
{
    esp_lcd_rgb_panel_config_t config = {
        .clk_src = LCD_CLK_SRC_PLL160M,
        .timings = timing,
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
    // An entry left at 0 would be GPIO 0.
    for (int i = 0; i < ESP_LCD_RGB_BUS_WIDTH_MAX; i++)
        config.data_gpio_nums[i] = GPIO_NUM_NC;

    esp_lcd_panel_handle_t panel;
    esp_err_t err = esp_lcd_new_rgb_panel(&config, &panel);
    if (err == ESP_OK)
        err = esp_lcd_panel_reset(panel);
    if (err == ESP_OK)
        err = esp_lcd_panel_init(panel);
    return err;
}

static void sample(sync_line_t *line)
{
    int level = gpio_get_level(line->gpio);
    line->edges += level && !line->level;
    line->high_samples += level;
    line->level = level;
}

static bool report(const sync_line_t *line, uint32_t samples, int64_t us)
{
    double hz = line->edges * 1e6 / us;
    double high = 100.0 * line->high_samples / samples;
    printf("%s: %.1f Hz (want %.1f), high %.2f%% (want %.2f%%)\n",
           line->name, hz, line->want_hz, high, line->want_high);
    bool ok = check(fabs(hz - line->want_hz) <= line->hz_margin, line->name, "frequency");
    return check(fabs(high - line->want_high) <= line->high_margin,
                 line->name, "high share (near 100% minus the wanted one: inverted)") && ok;
}

// Reads the pins back, so a wrong signal can be told from a wrong wire without a scope.
static bool measure_signal(void)
{
    const double h_total = timing.h_res + timing.hsync_front_porch +
                           timing.hsync_pulse_width + timing.hsync_back_porch;
    const double v_total = timing.v_res + timing.vsync_front_porch +
                           timing.vsync_pulse_width + timing.vsync_back_porch;
    const double line_hz = timing.pclk_hz / h_total;
    sync_line_t hsync = {
        .name = "HSYNC", .gpio = HSYNC_GPIO,
        .want_hz = line_hz, .hz_margin = line_hz * 0.01,
        .want_high = 100 * timing.hsync_pulse_width / h_total, .high_margin = 1,
    };
    sync_line_t vsync = {
        .name = "VSYNC", .gpio = VSYNC_GPIO,
        .want_hz = line_hz / v_total, .hz_margin = 1,
        .want_high = 100 * timing.vsync_pulse_width / v_total, .high_margin = 0.2,
    };

    // The pins stay outputs; this only connects their input side too.
    ESP_ERROR_CHECK(gpio_input_enable(hsync.gpio));
    ESP_ERROR_CHECK(gpio_input_enable(vsync.gpio));
    vTaskDelay(pdMS_TO_TICKS(100));

    // Starting inside a pulse must not count as an edge.
    hsync.level = gpio_get_level(hsync.gpio);
    vsync.level = gpio_get_level(vsync.gpio);
    uint32_t samples = 0;
    int64_t start = esp_timer_get_time(), us;
    do {
        sample(&hsync);
        sample(&vsync);
        samples++;
        us = esp_timer_get_time() - start;
    } while (us < MEASURE_US);

    printf("%lu samples in %lld us\n", (unsigned long)samples, us);
    bool ok = report(&hsync, samples, us);
    return report(&vsync, samples, us) && ok;
}

void app_main(void)
{
    esp_err_t err = start_signal();
    if (err != ESP_OK)
        printf("FAILED: starting the RGB panel: %s\n", esp_err_to_name(err));
    bool ok = err == ESP_OK && measure_signal();
    // The driver keeps sending the signal after this, for a look at the monitor.
    printf("RESULT: %s\n", ok ? "ok" : "failed");
}
