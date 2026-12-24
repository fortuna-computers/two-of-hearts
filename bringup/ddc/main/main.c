// Reads the monitor's EDID over the VGA cable, 100 times at each of three speeds, and prints what
// it says. Then, if BOOT is pressed, watches the codec and the monitor, on the same bus, while the
// monitor is turned off and unplugged.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "bus.h"
#include "edid.h"

#define BOOT_GPIO GPIO_NUM_35
#define BUTTON_POLL_MS 20
#define OFFER_MS 10000
#define WATCH_PERIOD_MS 500

#define READINGS 100
#define NORMAL_HZ 100000 // DDC's own speed
static const uint32_t speeds_hz[] = {NORMAL_HZ, 50000, 20000};
#define SPEED_COUNT (sizeof(speeds_hz) / sizeof(speeds_hz[0]))

typedef enum {
    GOOD,
    NO_ANSWER,
    TIMEOUT,
    BAD_HEADER,
    BAD_SUM,
    DIFFERENT,
    OUTCOMES
} outcome_t;

static const char *const outcome_names[OUTCOMES] = {"good",       "no answer", "timeout",
                                                    "bad header", "bad sum",   "different"};

static uint8_t edid[EDID_BLOCK_SIZE]; // the first good reading
static bool have_edid;

static outcome_t read_edid(uint8_t block[EDID_BLOCK_SIZE])
{
    bus_result_t result = bus_read(BUS_MONITOR, 0, block, EDID_BLOCK_SIZE);
    if (result != BUS_OK)
        return result == BUS_TIMEOUT ? TIMEOUT : NO_ANSWER;
    if (!edid_header_ok(block))
        return BAD_HEADER;
    if (!edid_sum_ok(block))
        return BAD_SUM;
    if (!have_edid) {
        memcpy(edid, block, EDID_BLOCK_SIZE);
        have_edid = true;
    }
    return memcmp(edid, block, EDID_BLOCK_SIZE) == 0 ? GOOD : DIFFERENT;
}

static void explain_bad(const uint8_t bad[EDID_BLOCK_SIZE], outcome_t outcome)
{
    printf("  first bad one (%s): ", outcome_names[outcome]);
    const uint8_t *want = have_edid ? edid : edid_header;
    int size = have_edid ? EDID_BLOCK_SIZE : EDID_HEADER_SIZE;
    for (int i = 0; i < size; i++) {
        if (bad[i] != want[i]) {
            printf("byte %d is 0x%02x instead of 0x%02x\n", i, bad[i], want[i]);
            return;
        }
    }
    printf("no good reading to compare it with\n");
    edid_print_raw(bad);
}

static bool test_speed(uint32_t hz)
{
    if (!bus_set_monitor_speed(hz))
        return false;

    static uint8_t block[EDID_BLOCK_SIZE], first_bad[EDID_BLOCK_SIZE];
    outcome_t bad_outcome = GOOD;
    int counts[OUTCOMES] = {0};
    for (int i = 0; i < READINGS; i++) {
        outcome_t outcome = read_edid(block);
        counts[outcome]++;
        bool has_data = outcome != GOOD && outcome != NO_ANSWER && outcome != TIMEOUT;
        if (has_data && bad_outcome == GOOD) {
            bad_outcome = outcome;
            memcpy(first_bad, block, EDID_BLOCK_SIZE);
        }
    }

    printf("%lu kHz:", (unsigned long)hz / 1000);
    for (int i = 0; i < OUTCOMES; i++)
        printf("%s %d %s", i ? "," : "", counts[i], outcome_names[i]);
    printf("\n");
    if (bad_outcome != GOOD)
        explain_bad(first_bad, bad_outcome);
    return counts[GOOD] == READINGS;
}

static bool read_extra_block(void)
{
    if (edid_extra_blocks(edid) == 0)
        return true;
    static uint8_t block[EDID_BLOCK_SIZE];
    bus_result_t result = bus_read(BUS_MONITOR, EDID_BLOCK_SIZE, block, EDID_BLOCK_SIZE);
    if (result != BUS_OK) {
        printf("FAILED: reading the first extra block: %s\n",
               result == BUS_TIMEOUT ? "timeout" : "no answer");
        return false;
    }
    printf("first extra block, type 0x%02x:\n", block[0]);
    edid_print_raw(block);
    if (!edid_sum_ok(block)) {
        printf("FAILED: the extra block's bytes don't add up to 0\n");
        return false;
    }
    return true;
}

static bool test_readings(void)
{
    bool normal_ok = false;
    for (int i = 0; i < SPEED_COUNT; i++) {
        bool ok = test_speed(speeds_hz[i]);
        if (speeds_hz[i] == NORMAL_HZ)
            normal_ok = ok;
    }
    if (!bus_set_monitor_speed(NORMAL_HZ))
        return false;
    if (!normal_ok)
        printf("FAILED: not every reading at %d kHz is good\n", NORMAL_HZ / 1000);
    if (!have_edid)
        return false;

    edid_print_raw(edid);
    edid_print(edid);
    return read_extra_block() && normal_ok;
}

static bool button_down(void)
{
    return gpio_get_level(BOOT_GPIO) == 0;
}

// Waits for the button to go down and up again. False if it isn't pressed in time.
static bool pressed_within(int ms)
{
    for (int waited = 0; waited < ms; waited += BUTTON_POLL_MS) {
        if (button_down()) {
            while (button_down())
                vTaskDelay(pdMS_TO_TICKS(BUTTON_POLL_MS));
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(BUTTON_POLL_MS));
    }
    return false;
}

static bus_result_t check_monitor(void)
{
    uint8_t header[EDID_HEADER_SIZE];
    bus_result_t result = bus_read(BUS_MONITOR, 0, header, sizeof(header));
    return result == BUS_OK && !edid_header_ok(header) ? BUS_WRONG : result;
}

// True if the codec never failed, not even once.
static bool watch(void)
{
    printf("watching: BOOT ends it\n");
    esp_log_level_set("i2c.master", ESP_LOG_NONE); // our own lines say what failed

    const int64_t start = esp_timer_get_time();
    int checks = 0, codec_failures = 0, monitor_failures = 0;
    int64_t codec_failed_at = 0, longest_us = 0;
    bus_result_t last_codec = BUS_OK, last_monitor = BUS_OK;
    do {
        int64_t now = esp_timer_get_time();
        bus_result_t codec = bus_check_codec();
        bus_result_t monitor = check_monitor();
        if (checks == 0 || codec != last_codec || monitor != last_monitor) {
            printf("%.1f s: codec %s, monitor %s; ", (now - start) / 1e6, bus_result_name(codec),
                   bus_result_name(monitor));
            bus_print_levels();
        }

        if (codec != BUS_OK && last_codec == BUS_OK)
            codec_failed_at = now;
        // The check that works again ends the failure, so it counts up to there.
        if (codec != BUS_OK || last_codec != BUS_OK) {
            int64_t lasted = esp_timer_get_time() - codec_failed_at;
            if (lasted > longest_us)
                longest_us = lasted;
        }
        checks++;
        codec_failures += codec != BUS_OK;
        monitor_failures += monitor != BUS_OK;
        last_codec = codec;
        last_monitor = monitor;
    } while (!pressed_within(WATCH_PERIOD_MS));

    printf("%d checks: the codec failed in %d, the monitor in %d\n", checks, codec_failures,
           monitor_failures);
    if (codec_failures)
        printf("FAILED: the codec was disturbed; the longest failure lasted %.1f s\n",
               longest_us / 1e6);
    return codec_failures == 0;
}

static bool offer_watch(void)
{
    const gpio_config_t button = {
        .pin_bit_mask = BIT64(BOOT_GPIO), .mode = GPIO_MODE_INPUT, .pull_up_en = true};
    ESP_ERROR_CHECK(gpio_config(&button));
    printf("press BOOT within %d s to watch the bus\n", OFFER_MS / 1000);
    return !pressed_within(OFFER_MS) || watch();
}

void app_main(void)
{
    bool ok = bus_check_lines() && bus_start() && bus_find_devices() && test_readings() &&
              offer_watch();
    printf("RESULT: %s\n", ok ? "ok" : "failed");
}
