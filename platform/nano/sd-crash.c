/* The driver sd's crash calls: the card with the registers only, after a kernel crash. No
 * interrupts, no locks, no memory and nothing of IDF's driver, which may be what broke. The data
 * moves through the controller's DMA, a few sectors at a time, from and to a buffer of this file's
 * own, and the end is found by asking. The CPU can't move it itself: on this chip, reading the FIFO
 * doesn't take the words out.
 *
 * The first call, and every describe, resets the controller and starts the card again, so the C6
 * and IDF's driver can't be used afterwards. sd.c must have opened the slot: the pins and the
 * controller's clock are as it left them. */
#include "sd.h"

#include <string.h>

#include "driver/gpio.h"
#include "esp_attr.h"
#include "hal/sd_types.h"
#include "hal/sdmmc_ll.h"
#include "rom/cache.h"
#include "platform.h"
#include "sd_protocol_defs.h"
#include "soc/sdmmc_reg.h"

#define SLOT 0
#define SECTOR_SIZE 512
#define CHUNK_SECTORS 8 /* 4 KB, the most that one descriptor of the DMA takes */
#define IF_COND_ARG 0x1AA
#define OCR_ARG 0x00FF8000 /* 2.7 to 3.6 V */
#define LIMIT_US (1000 * 1000) /* for each wait */
/* The controller's source is the 160 MHz PLL, which sd.c's use of the slot selected. */
#define SLOW_HOST_DIV 10 /* and then by 2 * SLOW_CARD_DIV: 400 kHz, to start a card */
#define SLOW_CARD_DIV 20
#define FAST_HOST_DIV 8 /* 20 MHz */

#define COMMAND_ERRORS (SDMMC_INTMASK_RTO | SDMMC_INTMASK_RCRC | SDMMC_INTMASK_RESP_ERR)
#define DATA_ERRORS (SDMMC_INTMASK_DTO | SDMMC_INTMASK_DCRC | SDMMC_INTMASK_HTO | \
                     SDMMC_INTMASK_SBE | SDMMC_INTMASK_EBE)

typedef enum { RESPONSE_NONE, RESPONSE_SHORT, RESPONSE_NO_CRC, RESPONSE_LONG } Response;
typedef enum { NO_DATA, DATA_IN, DATA_OUT } Data;

static struct {
    bool started;
    bool high_capacity; /* addresses are sectors, not bytes */
    uint32_t address;   /* of the card (RCA), in the high half */
    uint32_t cid[4], csd[4]; /* its identity and its size, as the card sent them, low word first */
} crash_card;

/* What the DMA reads and writes, each on cache lines of its own. */
static DRAM_ATTR __attribute__((aligned(128))) union {
    sdmmc_desc_t descriptor;
    uint8_t line[128];
} dma;
static DRAM_ATTR __attribute__((aligned(128))) uint8_t chunk[CHUNK_SECTORS * SECTOR_SIZE];

static sdmmc_dev_t *const hw = SDMMC_LL_GET_HW(0);

#define WAIT_UNTIL(condition)                             \
    for (uint64_t since_us = time_now_us(); !(condition);) \
        if (time_now_us() - since_us > LIMIT_US)          \
    return false

/* ---- Commands ---- */

/* The card's clock takes a new value only through a command of its own. */
static bool update_clock(void)
{
    sdmmc_hw_cmd_t command = { .card_num = SLOT, .update_clk_reg = 1, .wait_complete = 1,
                               .use_hold_reg = 1, .start_command = 1 };

    sdmmc_ll_set_command(hw, command);
    WAIT_UNTIL(sdmmc_ll_is_command_taken(hw));
    return true;
}

static bool set_clock(unsigned host_div, unsigned card_div)
{
    sdmmc_ll_enable_card_clock(hw, SLOT, false);
    if (!update_clock())
        return false;
    int __DECLARE_RCC_ATOMIC_ENV __attribute__((unused)); /* nothing else runs */
    sdmmc_ll_set_clock_div(hw, host_div);
    sdmmc_ll_set_card_clock_div(hw, SLOT, card_div);
    if (!update_clock())
        return false;
    sdmmc_ll_enable_card_clock(hw, SLOT, true);
    return update_clock();
}

/* Sends it and waits for the response, which is in hw->resp. Data moves afterwards. */
static bool command(unsigned index, uint32_t argument, Response response, Data data, bool stop)
{
    sdmmc_hw_cmd_t cmd = {
        .cmd_index = index,
        .response_expect = response != RESPONSE_NONE,
        .response_long = response == RESPONSE_LONG,
        .check_response_crc = response == RESPONSE_SHORT || response == RESPONSE_LONG,
        .data_expected = data != NO_DATA,
        .rw = data == DATA_OUT,
        .send_auto_stop = stop,
        .wait_complete = index != MMC_GO_IDLE_STATE,
        .send_init = index == MMC_GO_IDLE_STATE,
        .card_num = SLOT,
        .use_hold_reg = 1,
        .start_command = 1,
    };

    sdmmc_ll_clear_interrupt(hw, 0xffffffff);
    sdmmc_ll_set_command_arg(hw, argument);
    sdmmc_ll_set_command(hw, cmd);
    WAIT_UNTIL(sdmmc_ll_get_interrupt_raw(hw) & SDMMC_INTMASK_CMD_DONE);
    uint32_t errors = sdmmc_ll_get_interrupt_raw(hw) & COMMAND_ERRORS;
    return (errors & ~(response == RESPONSE_NO_CRC ? SDMMC_INTMASK_RCRC : 0)) == 0;
}

/* A command of the second set, which follows CMD55. */
static bool app_command(unsigned index, uint32_t argument, Response response)
{
    return command(MMC_APP_CMD, crash_card.address, RESPONSE_SHORT, NO_DATA, false) &&
           command(index, argument, response, NO_DATA, false);
}

static void keep_long_response(uint32_t to[4])
{
    for (int i = 0; i < 4; i++)
        to[i] = hw->resp[i];
}

static bool wait_not_busy(void)
{
    WAIT_UNTIL(!sdmmc_ll_is_card_data_busy(hw));
    return true;
}

/* ---- Starting ---- */

static bool reset_controller(void)
{
    sdmmc_ll_enable_global_interrupt(hw, false);
    sdmmc_ll_enable_interrupt(hw, 0xffffffff, false);
    sdmmc_ll_enable_dma(hw, false);
    sdmmc_ll_reset_controller(hw);
    sdmmc_ll_reset_fifo(hw);
    WAIT_UNTIL(sdmmc_ll_is_controller_reset_done(hw) && sdmmc_ll_is_fifo_reset_done(hw));
    sdmmc_ll_set_data_timeout(hw, 0xffffff);
    sdmmc_ll_set_response_timeout(hw, 255);
    return true;
}

/* As the SD specification's "card identification" and after it. */
static bool start_card(void)
{
    crash_card.address = 0;
    /* A crash may have come while sd.c had the card switched off. */
    gpio_set_level(GPIO_NUM_45, 0);
    if (!reset_controller())
        return false;
    sdmmc_ll_set_card_width(hw, SLOT, SD_BUS_WIDTH_1_BIT);
    if (!set_clock(SLOW_HOST_DIV, SLOW_CARD_DIV) ||
        !command(MMC_GO_IDLE_STATE, 0, RESPONSE_NONE, NO_DATA, false))
        return false;

    /* A card from before SD 2.0 doesn't answer this one, and then isn't told of high capacity. */
    bool version_2 = command(SD_SEND_IF_COND, IF_COND_ARG, RESPONSE_SHORT, NO_DATA, false);
    uint32_t argument = OCR_ARG | (version_2 ? SD_OCR_SDHC_CAP : 0);
    uint64_t since_us = time_now_us();
    do {
        if (!app_command(SD_APP_OP_COND, argument, RESPONSE_NO_CRC) ||
            time_now_us() - since_us > LIMIT_US)
            return false;
    } while (!(hw->resp[0] & MMC_OCR_MEM_READY));
    crash_card.high_capacity = hw->resp[0] & SD_OCR_SDHC_CAP;

    if (!command(MMC_ALL_SEND_CID, 0, RESPONSE_LONG, NO_DATA, false))
        return false;
    keep_long_response(crash_card.cid);
    if (!command(SD_SEND_RELATIVE_ADDR, 0, RESPONSE_SHORT, NO_DATA, false))
        return false;
    crash_card.address = hw->resp[0] & 0xffff0000;
    /* A selected card doesn't answer this one. */
    if (!command(MMC_SEND_CSD, crash_card.address, RESPONSE_LONG, NO_DATA, false))
        return false;
    keep_long_response(crash_card.csd);
    if (!command(MMC_SELECT_CARD, crash_card.address, RESPONSE_SHORT, NO_DATA, false) ||
        !wait_not_busy() || !app_command(SD_APP_SET_BUS_WIDTH, SD_ARG_BUS_WIDTH_4, RESPONSE_SHORT))
        return false;
    sdmmc_ll_set_card_width(hw, SLOT, SD_BUS_WIDTH_4_BIT);
    return command(MMC_SET_BLOCKLEN, SECTOR_SIZE, RESPONSE_SHORT, NO_DATA, false) &&
           set_clock(FAST_HOST_DIV, 0);
}

/* ---- Which card ---- */

/* In sectors of SECTOR_SIZE, or 0 if the card tells its size in a way that isn't known here. */
static uint64_t card_sectors(void)
{
    uint32_t *csd = crash_card.csd;

    switch (SD_CSD_CSDVER(csd)) {
    case SD_CSD_CSDVER_1_0: {
        unsigned block_len = SD_CSD_READ_BL_LEN(csd); /* a power of 2: 9 is 512 bytes */
        return block_len < 9 ? 0 : (uint64_t)SD_CSD_CAPACITY(csd) << (block_len - 9);
    }
    case SD_CSD_CSDVER_2_0:
        /* Not SD_CSD_V2_CAPACITY, whose 32 bits are too few for 2 TB. */
        return ((uint64_t)SD_CSD_V2_C_SIZE(csd) + 1) << 10;
    default:
        return 0;
    }
}

/* Always starts the card again: it may be another one than before. */
Error sd_crash_describe(DiskInfo *info)
{
    char name[8];

    if (!sd_slot_open)
        return ERROR_GONE;
    crash_card.started = start_card();
    if (!crash_card.started)
        return ERROR_NO_ANSWER;
    uint64_t sectors = card_sectors();
    if (sectors == 0)
        return ERROR_NOT_SUPPORTED;
    SD_CID_PNM_CPY(crash_card.cid, name);
    sd_fill_info(info, sectors, SD_CID_MID(crash_card.cid), name, SD_CID_PSN(crash_card.cid));
    return OK;
}

/* ---- Sectors ---- */

/* Before the DMA starts, so that the memory has what the CPU wrote, and after it ends, so that the
 * CPU reads what is in the memory. */
static void sync_cache(const void *start, size_t size)
{
    Cache_WriteBack_Invalidate_Addr(CACHE_MAP_L1_DCACHE, (uint32_t)start, size);
}

static void prepare_dma(size_t size)
{
    dma.descriptor = (sdmmc_desc_t){ .first_descriptor = 1, .last_descriptor = 1,
                                     .second_address_chained = 1, .owned_by_idmac = 1,
                                     .buffer1_size = size, .buffer1_ptr = chunk };
    sync_cache(&dma, sizeof dma);
    sync_cache(chunk, sizeof chunk);
    sdmmc_ll_init_dma(hw);
    sdmmc_ll_set_desc_addr(hw, (uint32_t)&dma.descriptor);
    sdmmc_ll_enable_dma(hw, true);
    sdmmc_ll_poll_demand(hw);
}

static bool wait_data_end(void)
{
    WAIT_UNTIL(sdmmc_ll_get_interrupt_raw(hw) & (SDMMC_INTMASK_DATA_OVER | DATA_ERRORS));
    return !(sdmmc_ll_get_interrupt_raw(hw) & DATA_ERRORS);
}

/* At most CHUNK_SECTORS, from or to `chunk`. */
static bool move_chunk(uint64_t sector, uint32_t count, bool out)
{
    bool several = count > 1;
    unsigned index = out ? (several ? MMC_WRITE_BLOCK_MULTIPLE : MMC_WRITE_BLOCK_SINGLE)
                         : (several ? MMC_READ_BLOCK_MULTIPLE : MMC_READ_BLOCK_SINGLE);
    uint32_t argument = (uint32_t)(crash_card.high_capacity ? sector : sector * SECTOR_SIZE);

    sdmmc_ll_reset_fifo(hw);
    WAIT_UNTIL(sdmmc_ll_is_fifo_reset_done(hw));
    sdmmc_ll_set_block_size(hw, SECTOR_SIZE);
    sdmmc_ll_set_data_transfer_len(hw, count * SECTOR_SIZE);
    prepare_dma(count * SECTOR_SIZE);
    if (!command(index, argument, RESPONSE_SHORT, out ? DATA_OUT : DATA_IN, several) ||
        !wait_data_end())
        return false;
    if (several) /* the controller ends it with CMD12 */
        WAIT_UNTIL(sdmmc_ll_get_interrupt_raw(hw) & SDMMC_INTMASK_ACD);
    sync_cache(chunk, sizeof chunk);
    return wait_not_busy(); /* a card saves what was written now */
}

static Error crash_move(uint64_t sector, uint32_t count, void *to, const void *from)
{
    if (!sd_slot_open)
        return ERROR_GONE;
    if (!crash_card.started) {
        if (!start_card())
            return ERROR_NO_ANSWER;
        crash_card.started = true;
    }
    for (uint32_t done = 0; done < count;) {
        uint32_t part = count - done < CHUNK_SECTORS ? count - done : CHUNK_SECTORS;
        size_t offset = (size_t)done * SECTOR_SIZE;

        if (from)
            memcpy(chunk, (const uint8_t *)from + offset, (size_t)part * SECTOR_SIZE);
        if (!move_chunk(sector + done, part, from != NULL)) {
            crash_card.started = false; /* the next call starts again from zero */
            return ERROR_NO_ANSWER;
        }
        if (to)
            memcpy((uint8_t *)to + offset, chunk, (size_t)part * SECTOR_SIZE);
        done += part;
    }
    return OK;
}

Error sd_crash_read(uint64_t sector, uint32_t count, void *to)
{
    return crash_move(sector, count, to, NULL);
}

Error sd_crash_write(uint64_t sector, uint32_t count, const void *from)
{
    return crash_move(sector, count, NULL, from);
}
