#include "flash.h"

#include <stdint.h>
#include <stdio.h>

#include "esp_err.h"
#include "esp_flash.h"
#include "esp_timer.h"

#define PLACE 0x800000 // far past the firmware, and empty on our board
#define PLACE_SIZE (64 * 1024)
#define CHUNK 4096
#define ERASED 0xFF

static uint8_t chunk[CHUNK];

static bool succeeded(esp_err_t err, const char *what)
{
    if (err != ESP_OK)
        printf("FAILED: flash: %s at 0x%X: %s\n", what, PLACE, esp_err_to_name(err));
    return err == ESP_OK;
}

// Different in every chunk, so that a write in the wrong place shows.
static uint8_t pattern(int offset)
{
    return offset ^ offset >> 8;
}

static uint8_t erased(int offset)
{
    return ERASED;
}

static bool holds(uint8_t (*expected)(int offset), const char *what)
{
    for (int start = 0; start < PLACE_SIZE; start += CHUNK) {
        if (!succeeded(esp_flash_read(esp_flash_default_chip, chunk, PLACE + start, CHUNK),
                       "reading"))
            return false;
        for (int i = 0; i < CHUNK; i++) {
            if (chunk[i] != expected(start + i)) {
                printf("FAILED: flash: 0x%02X at 0x%X, not %s\n", chunk[i], PLACE + start + i,
                       what);
                return false;
            }
        }
    }
    return true;
}

static bool write_pattern(void)
{
    for (int start = 0; start < PLACE_SIZE; start += CHUNK) {
        for (int i = 0; i < CHUNK; i++)
            chunk[i] = pattern(start + i);
        if (!succeeded(esp_flash_write(esp_flash_default_chip, chunk, PLACE + start, CHUNK),
                       "writing"))
            return false;
    }
    return true;
}

bool flash_exercise(void)
{
    if (!holds(erased, "empty: nothing written"))
        return false;

    int64_t start = esp_timer_get_time();
    bool written = write_pattern();
    int64_t write_us = esp_timer_get_time() - start;
    bool right = written && holds(pattern, "what was written");

    // Even after a failure, so that the next run finds the place empty.
    start = esp_timer_get_time();
    if (!succeeded(esp_flash_erase_region(esp_flash_default_chip, PLACE, PLACE_SIZE), "erasing"))
        return false;
    int64_t erase_us = esp_timer_get_time() - start;

    printf("flash: %d KB written in %.1f ms, erased in %.1f ms\n", PLACE_SIZE / 1024,
           write_us / 1000.0, erase_us / 1000.0);
    return right && holds(erased, "erased");
}
