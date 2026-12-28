#include "slot.h"

#include <stdint.h>
#include <stdio.h>

#include "driver/gpio.h"
#include "driver/sdmmc_host.h"
#include "esp_heap_caps.h"
#include "sd_protocol_defs.h"
#include "sdmmc_cmd.h"

#define SLOT SDMMC_HOST_SLOT_0
#define FIRST_LINE_GPIO 39
#define LAST_LINE_GPIO 44
#define BUS_LINES 4
#define LINE_DRIVE GPIO_DRIVE_CAP_1 // IDF's maximum breaks writes (bringup/sd)
#define COMMAND_TIMEOUT_MS 100
#define IF_COND_ARG 0x1AA // 3.3 V, and a pattern that the card must repeat
#define SECTOR_SIZE 512
#define READ_SECTORS 128
#define DMA_ALIGNMENT 128 // the longest cache line

static sdmmc_card_t card;
static void *sectors;
static bool used; // a card was started, or tried, since the slot was opened

static void soften_lines(void)
{
    for (int gpio = FIRST_LINE_GPIO; gpio <= LAST_LINE_GPIO; gpio++)
        ESP_ERROR_CHECK(gpio_set_drive_capability(gpio, LINE_DRIVE));
}

static esp_err_t open_slot(void)
{
    sdmmc_slot_config_t config = SDMMC_SLOT_CONFIG_DEFAULT();
    // The default is 8 lines here, and the other 4 are the card's power switch and VGA pins.
    config.width = BUS_LINES;
    esp_err_t err = sdmmc_host_init();
    if (err == ESP_OK)
        err = sdmmc_host_init_slot(SLOT, &config);
    if (err == ESP_OK)
        soften_lines();
    return err;
}

bool slot_init(void)
{
    sectors = heap_caps_aligned_alloc(DMA_ALIGNMENT, READ_SECTORS * SECTOR_SIZE,
                                      MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    if (sectors == NULL) {
        printf("FAILED: no memory for the sectors\n");
        return false;
    }
    const esp_err_t err = open_slot();
    if (err != ESP_OK)
        printf("FAILED: opening the slot: %s\n", esp_err_to_name(err));
    return err == ESP_OK;
}

// A card that was not started yet listens only at up to 400 kHz, on one line. IDF has a slot like
// that only when it is new: after a card used 4 lines, sdmmc_host_set_bus_width can't go back to 1.
static esp_err_t slow_down(void)
{
    if (!used)
        return ESP_OK;
    const esp_err_t err = sdmmc_host_deinit();
    if (err != ESP_OK)
        return err;
    used = false;
    return open_slot();
}

esp_err_t slot_start_card(void)
{
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SLOT;
    host.max_freq_khz = SDMMC_FREQ_HIGHSPEED;
    esp_err_t err = slow_down();
    if (err != ESP_OK)
        return err;
    used = true;
    err = sdmmc_card_init(&host, &card);
    soften_lines(); // the change to 4 lines sets D3 to the maximum again
    return err;
}

esp_err_t slot_ask_status(void)
{
    return sdmmc_get_status(&card);
}

static esp_err_t send(sdmmc_command_t *command)
{
    command->timeout_ms = COMMAND_TIMEOUT_MS;
    const esp_err_t err = sdmmc_host_do_transaction(SLOT, command);
    return err == ESP_OK ? command->error : err;
}

esp_err_t slot_probe(void)
{
    sdmmc_command_t reset = {.opcode = MMC_GO_IDLE_STATE, .flags = SCF_CMD_BC | SCF_RSP_R0};
    sdmmc_command_t if_cond = {
        .opcode = SD_SEND_IF_COND,
        .arg = IF_COND_ARG,
        .flags = SCF_CMD_BCR | SCF_RSP_R7,
    };
    esp_err_t err = slow_down();
    if (err == ESP_OK)
        err = send(&reset);
    if (err == ESP_OK)
        err = send(&if_cond);
    if (err == ESP_OK && (if_cond.response[0] & 0xFF) != (IF_COND_ARG & 0xFF))
        err = ESP_ERR_INVALID_RESPONSE;
    return err;
}

esp_err_t slot_read(void)
{
    return sdmmc_read_sectors(&card, sectors, 0, READ_SECTORS);
}

void slot_print_card(void)
{
    sdmmc_card_print_info(stdout, &card);
    printf("card: %d kHz, %d lines\n", card.real_freq_khz, 1 << card.log_bus_width);
}
