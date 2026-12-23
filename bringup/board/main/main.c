// Says what chip and memory the board has, and checks them against sdkconfig.common.
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "esp_chip_info.h"
#include "esp_cpu.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_psram.h"
#include "esp_timer.h"
#include "sdkconfig.h"

#define KB 1024
#define MB (1024 * 1024)
#define FLASH_MB 16
#define PSRAM_MB 32

static bool check(bool ok, const char *what)
{
    if (!ok)
        printf("FAILED: %s\n", what);
    return ok;
}

static void show_chip(void)
{
    esp_chip_info_t chip;
    esp_chip_info(&chip);
    printf("chip: revision %d.%d, %d cores\n",
           chip.revision / 100, chip.revision % 100, chip.cores);
}

// Counts cycles against the timer, which runs from the crystal and not from the CPU clock.
static bool test_cpu_clock(void)
{
    int64_t start = esp_timer_get_time();
    uint32_t cycles = esp_cpu_get_cycle_count();
    while (esp_timer_get_time() - start < 200000) {
    }
    cycles = esp_cpu_get_cycle_count() - cycles;
    int64_t us = esp_timer_get_time() - start;
    double mhz = (double)cycles / us;
    printf("cpu: %.2f MHz measured, %d configured\n", mhz, CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);
    return check(mhz > CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ * 0.99 &&
                 mhz < CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ * 1.01, "CPU clock");
}

static bool test_flash(void)
{
    uint32_t size = 0;
    esp_err_t err = esp_flash_get_physical_size(NULL, &size);
    printf("flash: %" PRIu32 " MB (%s)\n", size / MB, esp_err_to_name(err));
    return check(err == ESP_OK && size == FLASH_MB * MB, "flash size");
}

static void show_internal_ram(void)
{
    const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    printf("L2 cache: %d KB\n", CONFIG_CACHE_L2_CACHE_SIZE / KB);
    printf("internal RAM: heap %zu KB, free %zu KB, largest block %zu KB\n",
           heap_caps_get_total_size(caps) / KB, heap_caps_get_free_size(caps) / KB,
           heap_caps_get_largest_free_block(caps) / KB);
    heap_caps_print_heap_info(caps);
}

// Each word holds its own address, so a fault in an address line shows up too;
// the second pass, inverted, gives every bit both values.
static bool test_pattern(uint32_t *mem, size_t words, uint32_t invert)
{
    for (size_t i = 0; i < words; i++)
        mem[i] = (uint32_t)&mem[i] ^ invert;
    for (size_t i = 0; i < words; i++) {
        uint32_t want = (uint32_t)&mem[i] ^ invert, got = mem[i];
        if (got != want) {
            printf("PSRAM at %p: wrote %08" PRIx32 ", read %08" PRIx32 "\n",
                   &mem[i], want, got);
            return false;
        }
    }
    return true;
}

static bool test_psram(void)
{
    size_t size = esp_psram_get_size();
    size_t block = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    uint32_t *mem = heap_caps_malloc(block, MALLOC_CAP_SPIRAM);
    printf("PSRAM: %zu MB at %d MHz, testing %zu KB\n",
           size / MB, CONFIG_SPIRAM_SPEED, block / KB);
    // Nearly all of it must be testable, or the pattern proves little.
    if (!check(size == PSRAM_MB * MB, "PSRAM size") ||
        !check(mem != NULL && block > size / 10 * 9, "PSRAM allocation")) {
        heap_caps_free(mem);
        return false;
    }
    int64_t start = esp_timer_get_time();
    bool ok = test_pattern(mem, block / sizeof *mem, 0) &&
              test_pattern(mem, block / sizeof *mem, UINT32_MAX);
    printf("PSRAM: pattern test took %lld ms\n", (esp_timer_get_time() - start) / 1000);
    heap_caps_free(mem);
    return check(ok, "PSRAM pattern");
}

void app_main(void)
{
    show_chip();
    show_internal_ram();
    // Every test runs, even after a failure.
    bool ok = test_cpu_clock();
    ok = test_flash() && ok;
    ok = test_psram() && ok;
    printf("RESULT: %s\n", ok ? "ok" : "failed");
}
