/* The driver sd: the microSD card in the Nano's slot, over IDF's SDMMC driver.
 *
 * The SDMMC controller has two slots: the card is on slot 0 and the C6 (c6.c) on slot 1. IDF's
 * functions for one slot can run beside those of the other, except that removing the last slot also
 * deletes the controller, maybe while the other side is adding its slot. So it is never deleted
 * (__wrap_sd_host_del_controller, below). */
#include "sd.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/sd_host.h"
#include "driver/sdmmc_host.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_ldo_regulator.h"
#include "log.h"
#include "platform.h"
#include "sd_protocol_defs.h"
#include "sdmmc_cmd.h"

#define SLOT SDMMC_HOST_SLOT_0
#define BUS_LINES 4
#define FIRST_LINE_GPIO 39
#define LAST_LINE_GPIO 44
#define POWER_OFF_GPIO GPIO_NUM_45 /* high switches the card off */
/* IDF drives the lines with the maximum, and then writes fail on this board at any clock. */
#define LINE_DRIVE GPIO_DRIVE_CAP_1
#define LDO_CHANNEL 4 /* feeds GPIO 39-48 and the card */
#define LDO_MV 3300
#define OFF_MS 500
#define STARTUP_MS 100
#define PROBE_TIMEOUT_MS 100
#define IF_COND_ARG 0x1AA /* 3.3 V, and a pattern that the card must repeat */
#define SECTOR_SIZE 512
#define BUFFER_SECTORS 32 /* for data that the controller can't reach */
#define DMA_ALIGNMENT 128 /* the longest cache line */
#define TRIES 3 /* of a transfer whose data was spoiled on the wires, and of starting a card */

bool sd_slot_open;

static Lock bus_lock; /* the slot, the card and all below: held during every use of the hardware */
static Lock values_lock; /* never held: what show reads are single words */
static sdmmc_card_t card;
static uint8_t *buffer;
static esp_ldo_channel_handle_t ldo;
static bool used;       /* a card was started, or tried, since the slot was opened */
static int failed_starts; /* of the card that is in; TRIES: left alone until it is taken out */
static Device *device;  /* the card that was announced, or NULL */
static uintptr_t card_number; /* the driver_data of its device: a call on an older one is gone */

/* For show: plain copies, so that reading them never waits for the card. */
static uint64_t sectors;
static unsigned clock_khz;

/* IDF takes a controller with slots as in use, and answers this. */
esp_err_t __wrap_sd_host_del_controller(sd_host_ctlr_handle_t controller);

esp_err_t __wrap_sd_host_del_controller(sd_host_ctlr_handle_t controller)
{
    (void)controller;
    return ESP_ERR_INVALID_STATE;
}

/* ---- The slot and the card. All with bus_lock held ---- */

static bool idf_ok(esp_err_t e, const char *what)
{
    if (e != ESP_OK)
        log_error("sd", "%s: %s", what, esp_err_to_name(e));
    return e == ESP_OK;
}

static void soften_lines(void)
{
    for (int gpio = FIRST_LINE_GPIO; gpio <= LAST_LINE_GPIO; gpio++)
        gpio_set_drive_capability(gpio, LINE_DRIVE);
}

static bool open_slot(void)
{
    sdmmc_slot_config_t config = SDMMC_SLOT_CONFIG_DEFAULT();

    /* The default is 8 lines, and the other 4 are the card's power switch and VGA pins. */
    config.width = BUS_LINES;
    if (!idf_ok(sdmmc_host_init(), "starting the controller") ||
        !idf_ok(sdmmc_host_init_slot(SLOT, &config), "opening the slot"))
        return false;
    sd_slot_open = true;
    used = false;
    soften_lines();
    return true;
}

static void close_slot(void)
{
    if (!sd_slot_open)
        return;
    sd_slot_open = false;
    idf_ok(sdmmc_host_deinit_slot(SLOT), "closing the slot");
}

/* A card that wasn't started listens only on one line. IDF has a slot like that only when it is
 * new: after 4 lines were used it can't go back to 1. */
static bool fresh_slot(void)
{
    if (sd_slot_open && !used)
        return true;
    close_slot();
    return open_slot();
}

static void power_cycle(void)
{
    close_slot();
    /* Or the lines would feed the card while it is off. */
    gpio_config_t lines = { .mode = GPIO_MODE_INPUT };
    for (int gpio = FIRST_LINE_GPIO; gpio <= LAST_LINE_GPIO; gpio++)
        lines.pin_bit_mask |= BIT64(gpio);
    idf_ok(gpio_config(&lines), "releasing the lines");

    gpio_set_level(POWER_OFF_GPIO, 1);
    gpio_set_direction(POWER_OFF_GPIO, GPIO_MODE_OUTPUT);
    thread_sleep(OFF_MS);
    gpio_set_level(POWER_OFF_GPIO, 0);
    thread_sleep(STARTUP_MS);
}

static bool send(sdmmc_command_t *command)
{
    command->timeout_ms = PROBE_TIMEOUT_MS;
    return sdmmc_host_do_transaction(SLOT, command) == ESP_OK && command->error == ESP_OK;
}

/* True if there is a card, which it resets (CMD0 and CMD8, 1.2 ms). Cards from before SD 2.0, of up
 * to 2 GB, don't know CMD8 and aren't found. */
static bool probe(void)
{
    sdmmc_command_t reset = { .opcode = MMC_GO_IDLE_STATE, .flags = SCF_CMD_BC | SCF_RSP_R0 };
    sdmmc_command_t if_cond = { .opcode = SD_SEND_IF_COND, .arg = IF_COND_ARG,
                                .flags = SCF_CMD_BCR | SCF_RSP_R7 };

    return fresh_slot() && send(&reset) && send(&if_cond) &&
           (if_cond.response[0] & 0xFF) == (IF_COND_ARG & 0xFF);
}

/* Everything a new card needs before its sectors can be read. */
static bool start_card(void)
{
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();

    host.slot = SLOT;
    host.max_freq_khz = SDMMC_FREQ_HIGHSPEED;
    host.dma_aligned_buffer = buffer;
    host.unaligned_multi_block_rw_max_chunk_size = BUFFER_SECTORS;
    if (!fresh_slot())
        return false;
    used = true;
    esp_err_t e = sdmmc_card_init(&host, &card);
    soften_lines(); /* the change to 4 lines set D3 to the maximum again */
    if (!idf_ok(e, "starting the card"))
        return false;
    if (card.csd.sector_size != SECTOR_SIZE) {
        log_error("sd", "the card has sectors of %d bytes", card.csd.sector_size);
        return false;
    }
    return true;
}

static bool card_answers(void)
{
    return sdmmc_get_status(&card) == ESP_OK;
}

/* The started card stopped answering. Switching it off and on frees a stuck one. Returns
 * ERROR_NO_ANSWER if a card is there, so that the driver is restarted, or ERROR_GONE and in
 * `removed` the device to remove without the lock. */
static Error lost_card(Device **removed)
{
    *removed = NULL;
    power_cycle();
    if (probe())
        return ERROR_NO_ANSWER;
    *removed = device;
    device = NULL;
    sectors = 0;
    clock_khz = 0;
    return ERROR_GONE;
}

/* ---- The card comes and goes. Without the lock ---- */

/* Announces the card in the slot, if there is one that wasn't announced yet. */
static Error add_card(void)
{
    char name[sizeof(((Device *)0)->name)];

    lock(&bus_lock);
    if (device) {
        unlock(&bus_lock);
        return OK;
    }
    bool found = probe();
    if (!found)
        failed_starts = 0;
    if (!found || failed_starts >= TRIES) {
        unlock(&bus_lock);
        return OK;
    }
    if (!start_card()) {
        if (++failed_starts == TRIES)
            log_error("sd", "the card can't be used; take it out and put it in to try again");
        unlock(&bus_lock);
        return OK;
    }
    failed_starts = 0;
    sectors = (uint64_t)card.csd.capacity;
    clock_khz = (unsigned)card.real_freq_khz;
    uintptr_t number = ++card_number;
    snprintf(name, sizeof name, "SD card %s", card.cid.name);
    unlock(&bus_lock);

    /* Not held: the module may read inside its added_event. */
    Device *d = device_add(&sd_driver.common, name, (void *)number);

    lock(&bus_lock);
    device = d;
    unlock(&bus_lock);
    return d ? OK : ERROR_NO_MEMORY;
}

/* ---- Start and stop ---- */

void sd_init(void)
{
    lock_init(&bus_lock);
    lock_init(&values_lock);
}

static Error start(void)
{
    if (!ldo) {
        esp_ldo_channel_config_t config = { .chan_id = LDO_CHANNEL, .voltage_mv = LDO_MV };
        if (!idf_ok(esp_ldo_acquire_channel(&config, &ldo), "the card's supply (LDO 4)"))
            return ERROR_NO_ANSWER;
        thread_sleep(STARTUP_MS);
    }
    if (!buffer)
        buffer = heap_caps_aligned_alloc(DMA_ALIGNMENT, BUFFER_SECTORS * SECTOR_SIZE,
                                         MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    if (!buffer)
        return ERROR_NO_MEMORY;
    lock(&bus_lock);
    failed_starts = 0;
    bool open = fresh_slot();
    unlock(&bus_lock);
    return open ? add_card() : ERROR_NO_ANSWER;
}

static void stop(void)
{
    lock(&bus_lock);
    close_slot();
    device = NULL; /* the kernel removes it */
    sectors = 0;
    clock_khz = 0;
    unlock(&bus_lock);
}

static Error check(void)
{
    Device *removed = NULL;
    Error e = OK;

    lock(&bus_lock);
    if (device && !card_answers())
        e = lost_card(&removed);
    unlock(&bus_lock);

    if (removed)
        device_remove(removed);
    if (e == ERROR_NO_ANSWER)
        return e;
    return add_card();
}

/* ---- Sectors ---- */

static bool is_present(const Device *d)
{
    return device && (uintptr_t)d->driver_data == card_number;
}

/* from: what to write, or NULL to read into `to`. */
static Error transfer(Device *d, uint64_t sector, uint32_t count, void *to, const void *from)
{
    Device *removed = NULL;
    Error e = OK;

    lock(&bus_lock);
    if (!is_present(d)) {
        e = ERROR_GONE;
    } else if (count > sectors || sector > sectors - count) {
        e = ERROR_BAD_REQUEST;
    } else {
        esp_err_t got = ESP_OK;
        for (int i = 0; i < TRIES; i++) {
            got = from ? sdmmc_write_sectors(&card, from, (size_t)sector, count)
                       : sdmmc_read_sectors(&card, to, (size_t)sector, count);
            if (got != ESP_ERR_INVALID_CRC)
                break;
        }
        if (got == ESP_ERR_NO_MEM) {
            e = ERROR_NO_MEMORY;
        } else if (got != ESP_OK) {
            log_error("sd", "cannot %s %" PRIu32 " sectors at %" PRIu64 ": %s",
                      from ? "write" : "read", count, sector, esp_err_to_name(got));
            e = card_answers() ? ERROR_DISK_DAMAGED : lost_card(&removed);
        }
    }
    unlock(&bus_lock);

    if (removed)
        device_remove(removed);
    return e;
}

static Error read_sectors(Device *d, uint64_t sector, uint32_t count, void *to)
{
    return transfer(d, sector, count, to, NULL);
}

static Error write_sectors(Device *d, uint64_t sector, uint32_t count, const void *from)
{
    return transfer(d, sector, count, NULL, from);
}

/* A write returns only when the card has saved it, so there is only to see that it is still there. */
static Error flush(Device *d)
{
    Device *removed = NULL;
    Error e = OK;

    lock(&bus_lock);
    if (!is_present(d))
        e = ERROR_GONE;
    else if (!card_answers())
        e = lost_card(&removed);
    unlock(&bus_lock);

    if (removed)
        device_remove(removed);
    return e;
}

void sd_fill_info(DiskInfo *info, uint64_t card_sectors, unsigned maker, const char *name,
                  uint32_t serial_number)
{
    *info = (DiskInfo){ .sector_size = SECTOR_SIZE, .sectors = card_sectors };
    snprintf(info->maker, sizeof info->maker, "0x%02x", maker);
    snprintf(info->name, sizeof info->name, "%s", name);
    snprintf(info->serial_number, sizeof info->serial_number, "%08" PRIx32, serial_number);
}

static Error describe(Device *d, DiskInfo *info)
{
    lock(&bus_lock);
    bool present = is_present(d);
    if (present)
        sd_fill_info(info, sectors, (unsigned)card.cid.mfg_id, card.cid.name,
                     (uint32_t)card.cid.serial);
    unlock(&bus_lock);
    return present ? OK : ERROR_GONE;
}

static const Value values[] = {
    { "sectors", VALUE_UNSIGNED64, .where = &sectors, .help = "of 512 bytes; 0 without a card" },
    { "clock_khz", VALUE_UNSIGNED, &clock_khz, .help = "of the card's lines" },
    { 0 },
};

DiskDriver sd_driver = {
    .common = { .part = { .name = "sd", .lock = &values_lock, .values = values },
                .type = "disk", .start = start, .stop = stop },
    .describe = describe,
    .read = read_sectors,
    .write = write_sectors,
    .flush = flush,
    .check = check,
    .crash_disk_describe = sd_crash_describe,
    .crash_disk_read = sd_crash_read,
    .crash_disk_write = sd_crash_write,
};
