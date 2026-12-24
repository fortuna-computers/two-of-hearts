// Mounts the microSD card at 20 and at 40 MHz and, at each, writes, reads and checks a file
// with the buffer in internal RAM and in PSRAM. The speeds are only printed. The file is
// deleted at the end, and the card is never formatted.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "driver/sdmmc_host.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_ldo_regulator.h"
#include "esp_random.h"

#include "card.h"
#include "file_test.h"

typedef struct {
    const char *name;
    uint32_t caps;
    void *block;
} buffer_t;

static buffer_t buffers[] = {
    {.name = "internal RAM", .caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA},
    {.name = "PSRAM", .caps = MALLOC_CAP_SPIRAM},
};
#define BUFFER_COUNT (sizeof(buffers) / sizeof(buffers[0]))

static const int clocks_khz[] = {SDMMC_FREQ_DEFAULT, SDMMC_FREQ_HIGHSPEED};
#define CLOCK_COUNT (sizeof(clocks_khz) / sizeof(clocks_khz[0]))

// The card and its pins take their supply from here. We hold it ourselves, because the video
// needs it too, and IDF's card driver would want it alone.
static bool power_card_pins(void)
{
    const esp_ldo_channel_config_t config = {.chan_id = 4, .voltage_mv = 3300};
    esp_ldo_channel_handle_t ldo;
    esp_err_t err = esp_ldo_acquire_channel(&config, &ldo);
    if (err != ESP_OK)
        printf("FAILED: LDO 4 at 3.3 V: %s\n", esp_err_to_name(err));
    return err == ESP_OK;
}

static bool alloc_buffers(void)
{
    for (int i = 0; i < BUFFER_COUNT; i++) {
        buffers[i].block = file_alloc_block(buffers[i].caps);
        if (!buffers[i].block) {
            printf("FAILED: no memory for the buffer in %s\n", buffers[i].name);
            return false;
        }
    }
    return true;
}

static bool test_buffer(const buffer_t *buffer, int khz)
{
    const uint32_t seed = esp_random();
    double write_speed, read_speed;
    if (!(file_write(buffer->block, seed, &write_speed) &&
          file_read(buffer->block, &read_speed)))
        return false;
    printf("%d kHz, %s: write %.2f MB/s, read %.2f MB/s\n", khz, buffer->name, write_speed,
           read_speed);
    if (!file_compare(buffer->block, seed))
        return false;
    printf("%d kHz, %s: data right\n", khz, buffer->name);
    return true;
}

static bool test_mounted(int khz)
{
    card_print();
    if (card_khz() != khz) {
        printf("FAILED: the card runs at %d kHz instead of %d\n", card_khz(), khz);
        return false;
    }
    if (!file_check_room())
        return false;
    bool ok = true;
    for (int i = 0; i < BUFFER_COUNT; i++)
        ok = test_buffer(&buffers[i], khz) && ok;
    return file_delete() && ok;
}

static bool test_clock(int khz)
{
    printf("--- %d kHz\n", khz);
    if (!card_mount(khz))
        return false;
    bool ok = test_mounted(khz);
    card_unmount();
    return ok;
}

void app_main(void)
{
    bool ok = power_card_pins() && alloc_buffers();
    if (ok) {
        card_power_cycle();
        for (int i = 0; i < CLOCK_COUNT; i++) {
            ok = test_clock(clocks_khz[i]) && ok;
            card_power_cycle();
        }
    }
    printf("RESULT: %s\n", ok ? "ok" : "failed");
}
