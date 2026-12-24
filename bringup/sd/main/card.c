#include "card.h"

#include <stdio.h>

#include "driver/gpio.h"
#include "driver/sdmmc_host.h"
#include "esp_err.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdmmc_cmd.h"

#define POWER_OFF_GPIO GPIO_NUM_45 // high turns the card off
#define FIRST_LINE_GPIO 39
#define LAST_LINE_GPIO 44
#define BUS_LINES 4
// IDF drives the card's lines with the maximum, 3, and then writes fail at any clock, even at
// 1 MHz. From 0 to 2 they work; 1 leaves margin on both sides.
#define LINE_DRIVE GPIO_DRIVE_CAP_1
#define OFF_MS 500
#define STARTUP_MS 100

static sdmmc_card_t *card; // NULL when unmounted

static int bus_lines(void)
{
    return 1 << card->log_bus_width;
}

static void soften_lines(void)
{
    for (int gpio = FIRST_LINE_GPIO; gpio <= LAST_LINE_GPIO; gpio++)
        ESP_ERROR_CHECK(gpio_set_drive_capability(gpio, LINE_DRIVE));
}

bool card_mount(int max_khz)
{
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;
    host.max_freq_khz = max_khz;

    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    // The default is 8 lines here, and the other 4 are the card's power switch and VGA pins.
    slot.width = BUS_LINES;

    const esp_vfs_fat_mount_config_t mount = {.format_if_mount_failed = false, .max_files = 2};
    esp_err_t err = esp_vfs_fat_sdmmc_mount(CARD_PATH, &host, &slot, &mount, &card);
    if (err != ESP_OK) {
        card = NULL;
        // ESP_FAIL is FatFs's refusal; the card's own errors have other codes.
        if (err == ESP_FAIL)
            printf("FAILED: the card answers, but has no file system we can mount: "
                   "it must be FAT32, not exFAT\n");
        else
            printf("FAILED: starting the card at %d kHz (is there one in the slot?): %s\n",
                   max_khz, esp_err_to_name(err));
        return false;
    }
    // Only now, because each mount sets the maximum again. Mounting itself only reads.
    soften_lines();
    if (bus_lines() != BUS_LINES) {
        printf("FAILED: the card uses %d lines instead of %d\n", bus_lines(), BUS_LINES);
        card_unmount();
        return false;
    }
    return true;
}

void card_unmount(void)
{
    ESP_ERROR_CHECK(esp_vfs_fat_sdcard_unmount(CARD_PATH, card));
    card = NULL;
}

void card_print(void)
{
    sdmmc_card_print_info(stdout, card);
    printf("card: %d kHz, %d lines\n", card->real_freq_khz, bus_lines());
}

int card_khz(void)
{
    return card->real_freq_khz;
}

void card_power_cycle(void)
{
    // The lines the driver leaves as outputs would feed the card while it is off.
    gpio_config_t lines = {.mode = GPIO_MODE_INPUT};
    for (int gpio = FIRST_LINE_GPIO; gpio <= LAST_LINE_GPIO; gpio++)
        lines.pin_bit_mask |= BIT64(gpio);
    ESP_ERROR_CHECK(gpio_config(&lines));

    ESP_ERROR_CHECK(gpio_set_level(POWER_OFF_GPIO, 1));
    ESP_ERROR_CHECK(gpio_set_direction(POWER_OFF_GPIO, GPIO_MODE_OUTPUT));
    vTaskDelay(pdMS_TO_TICKS(OFF_MS));
    ESP_ERROR_CHECK(gpio_set_level(POWER_OFF_GPIO, 0));
    vTaskDelay(pdMS_TO_TICKS(STARTUP_MS));
}
