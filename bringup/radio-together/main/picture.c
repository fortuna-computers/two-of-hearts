#include "picture.h"

#include <stdint.h>
#include <stdio.h>

#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_ldo_regulator.h"
#include "screens.h"
#include "wiring.h"

#define FRAMEBUFFER_SIZE (SCREEN_W * SCREEN_H)
#define CACHE_LINE 64

// A palette entry is 0x0RGB, and lines[] goes from R3 to B0.
static const routing_t palette_routing = {11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0};

static bool power_pins(void)
{
    const esp_ldo_channel_config_t config = {.chan_id = 4, .voltage_mv = 3300};
    esp_ldo_channel_handle_t ldo;
    const esp_err_t err = esp_ldo_acquire_channel(&config, &ldo);
    if (err != ESP_OK)
        printf("FAILED: LDO 4 at 3.3 V: %s\n", esp_err_to_name(err));
    return err == ESP_OK;
}

static void fill_with_noise(uint8_t *framebuffer)
{
    uint32_t noise = 1;
    for (int i = 0; i < FRAMEBUFFER_SIZE; i++) {
        noise ^= noise << 13;
        noise ^= noise >> 17;
        noise ^= noise << 5;
        framebuffer[i] = noise;
    }
}

bool picture_start(void)
{
    uint8_t *framebuffer = heap_caps_aligned_alloc(CACHE_LINE, FRAMEBUFFER_SIZE, MALLOC_CAP_SPIRAM);
    if (framebuffer == NULL) {
        printf("FAILED: no memory for the framebuffer\n");
        return false;
    }
    fill_with_noise(framebuffer);
    // Above all, no video on shorted lines.
    if (!power_pins() || !check_wiring() || !video_start(framebuffer))
        return false;
    route_colors(palette_routing);
    uint16_t colors[PALETTE_SIZE];
    make_system_palette(colors);
    video_set_palette(colors);
    return true;
}

bool picture_restart(void)
{
    if (!video_restart())
        return false;
    // Each new panel takes its pins again.
    route_colors(palette_routing);
    return true;
}

bool picture_report(const video_stats_t *stats)
{
    video_report(stats);
    const bool ok = stats->frames > 0 && stats->lost_frames == 0 && stats->late_buffers == 0 &&
                    stats->lines_behind == 0;
    if (!ok)
        printf("FAILED: late buffers, lost frames or a shifted picture\n");
    return ok;
}
