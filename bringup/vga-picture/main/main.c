// Checks the VGA color lines, then shows test pictures at 800x600 in RGB332.
// The BOOT button goes to the next picture.
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_ldo_regulator.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "screens.h"
#include "wiring.h"

#define BOOT_GPIO GPIO_NUM_35
#define MEASURE_US 200000

// VESA 800x600 at 60 Hz. Idle low makes both sync pulses positive.
static const esp_lcd_rgb_timing_t timing = {
    .pclk_hz = 40000000,
    .h_res = SCREEN_W,
    .hsync_front_porch = 40,
    .hsync_pulse_width = 128,
    .hsync_back_porch = 88,
    .v_res = SCREEN_H,
    .vsync_front_porch = 1,
    .vsync_pulse_width = 4,
    .vsync_back_porch = 23,
    .flags = {.hsync_idle_low = 1, .vsync_idle_low = 1},
};

static esp_lcd_panel_handle_t panel;
static uint8_t *framebuffer;

static bool succeeded(esp_err_t err, const char *what)
{
    if (err != ESP_OK)
        printf("FAILED: %s: %s\n", what, esp_err_to_name(err));
    return err == ESP_OK;
}

// GPIO 47 and 48 (B1 and B0) take their supply from here.
static bool power_blue_pins(void)
{
    const esp_ldo_channel_config_t config = {.chan_id = 4, .voltage_mv = 3300};
    esp_ldo_channel_handle_t ldo;
    return succeeded(esp_ldo_acquire_channel(&config, &ldo), "LDO 4 at 3.3 V");
}

static bool start_panel(void)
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
    // route_colors() connects these: the driver can't send one bit to two pins.
    for (int i = 0; i < ESP_LCD_RGB_BUS_WIDTH_MAX; i++)
        config.data_gpio_nums[i] = GPIO_NUM_NC;

    return succeeded(esp_lcd_new_rgb_panel(&config, &panel), "creating the RGB panel") &&
           succeeded(esp_lcd_panel_reset(panel), "resetting the RGB panel") &&
           succeeded(esp_lcd_panel_init(panel), "starting the RGB panel") &&
           succeeded(esp_lcd_rgb_panel_get_frame_buffer(panel, 1, (void **)&framebuffer),
                     "getting the framebuffer");
}

// Given its own framebuffer, the driver copies nothing: it writes the cache to PSRAM.
static void flush(void)
{
    ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel, 0, 0, SCREEN_W, SCREEN_H, framebuffer));
}

static void fill(uint8_t value)
{
    memset(framebuffer, value, SCREEN_W * SCREEN_H);
    flush();
}

// With a white screen, every color pin must be high for the visible part of the frame
// and at 0 V during HSYNC, near which monitors take their black level.
static bool check_color_signal(void)
{
    const double h_total = timing.h_res + timing.hsync_front_porch +
                           timing.hsync_pulse_width + timing.hsync_back_porch;
    const double v_total = timing.v_res + timing.vsync_front_porch +
                           timing.vsync_pulse_width + timing.vsync_back_porch;
    const double want_high = 100.0 * SCREEN_W * SCREEN_H / (h_total * v_total);
    const uint64_t hsync = 1ULL << HSYNC_GPIO;

    fill(0xFF);
    route_colors(picture_routing);
    for (int i = 0; i < ALL_LINES; i++)
        ESP_ERROR_CHECK(gpio_input_enable(lines[i].gpio));
    vTaskDelay(pdMS_TO_TICKS(100));

    uint32_t samples = 0, sync_samples = 0;
    uint32_t high[COLOR_LINES] = {0}, high_in_sync[COLOR_LINES] = {0};
    int64_t start = esp_timer_get_time();
    while (esp_timer_get_time() - start < MEASURE_US) {
        uint64_t before = read_pins(), pins = read_pins(), after = read_pins();
        bool in_sync = before & after & hsync;
        samples++;
        sync_samples += in_sync;
        for (int i = 0; i < COLOR_LINES; i++) {
            bool level = pins >> lines[i].gpio & 1;
            high[i] += level;
            high_in_sync[i] += level && in_sync;
        }
    }

    printf("colors: %lu samples, %lu during HSYNC; high share wanted: %.1f%%, 0%% in HSYNC\n",
           (unsigned long)samples, (unsigned long)sync_samples, want_high);
    if (sync_samples == 0) {
        printf("FAILED: no HSYNC seen\n");
        return false;
    }
    bool ok = true;
    for (int i = 0; i < COLOR_LINES; i++) {
        double share = 100.0 * high[i] / samples;
        double sync_share = 100.0 * high_in_sync[i] / sync_samples;
        bool line_ok = fabs(share - want_high) <= 2 && high_in_sync[i] == 0;
        printf("%s%s (GPIO %d): high %.1f%%, %.2f%% in HSYNC\n", line_ok ? "" : "FAILED: ",
               lines[i].name, lines[i].gpio, share, sync_share);
        ok = ok && line_ok;
    }
    return ok;
}

static void wait_for_boot_press(void)
{
    // Released first, so that holding the button changes the screen only once.
    for (int level = 0; level <= 1; level++) {
        while (gpio_get_level(BOOT_GPIO) == level)
            vTaskDelay(pdMS_TO_TICKS(20));
    }
}

static void show(const screen_t *screen)
{
    printf("screen: %s\n", screen->name);
    // Black in between: the old picture means nothing in the new routing.
    fill(0);
    route_colors(screen->routing);
    screen->draw(framebuffer);
    flush();
}

void app_main(void)
{
    // Each step needs the one before; above all, no video on shorted lines.
    bool ok = power_blue_pins() && check_wiring() && start_panel() && check_color_signal();
    printf("RESULT: %s\n", ok ? "ok" : "failed");
    if (!ok)
        return;

    ESP_ERROR_CHECK(gpio_set_direction(BOOT_GPIO, GPIO_MODE_INPUT));
    ESP_ERROR_CHECK(gpio_set_pull_mode(BOOT_GPIO, GPIO_PULLUP_ONLY));
    for (int i = 0;; i = (i + 1) % SCREEN_COUNT) {
        show(&screens[i]);
        wait_for_boot_press();
    }
}
