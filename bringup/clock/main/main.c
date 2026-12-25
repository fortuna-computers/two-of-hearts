// Shows the raw RTC counter and what else the chip kept through a reset. The PC runs the test
// (reset_test.py), because a reset may erase whatever this program would remember. At start it
// prints one BOOT line, and then obeys one-letter commands.
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "driver/uart.h"
#include "driver/uart_vfs.h"
#include "esp_err.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "soc/lp_system_reg.h"
#include "soc/pmu_reg.h"
#include "soc/rtc.h"
#include "soc/soc.h"

#define CONSOLE UART_NUM_0
#define RX_BUFFER 256

// Marked "Reserved" in rom/rtc.h: neither the ROM nor IDF uses it.
#define STORE_REG LP_SYSTEM_REG_LP_STORE0_REG
#define MARKER 0x2A0C10C5 // the same in reset_test.py

#define VDDBAT_MAIN 0      // always on the main power
#define VDDBAT_AUTOMATIC 2 // the chip switches to the battery by itself
#define VDDBAT_TIMEOUT_US 100000

#define CRYSTAL_HZ 32768
#define FREQUENCY_MS 10000

typedef struct {
    int reason;
    bool crystal;
    uint64_t counter;
    uint32_t store;
    uint32_t mode;
} state_t;

static uint32_t vddbat_mode(void)
{
    return REG_GET_FIELD(PMU_VDDBAT_CFG_REG, PMU_ANA_VDDBAT_MODE);
}

static state_t read_state(void)
{
    return (state_t){
        .reason = esp_rom_get_reset_reason(0),
        .crystal = rtc_clk_slow_src_get() == SOC_RTC_SLOW_CLK_SRC_XTAL32K,
        .counter = rtc_time_get(),
        .store = REG_READ(STORE_REG),
        .mode = vddbat_mode(),
    };
}

static void start_console(void)
{
    ESP_ERROR_CHECK(uart_driver_install(CONSOLE, RX_BUFFER, 0, 0, NULL, 0));
    uart_vfs_dev_use_driver(CONSOLE); // so that getchar() waits
    // The start leaves a stray 0xFF. The PC sends nothing before the BOOT line.
    ESP_ERROR_CHECK(uart_flush_input(CONSOLE));
}

// As in Espressif's "ESP32-P4 Battery Backup Solution", but with a time limit. IDF's startup
// writes 0 in the field, so this is needed after every start.
static void set_vddbat_mode(uint32_t mode)
{
    REG_SET_FIELD(PMU_HP_SLEEP_LP_DIG_POWER_REG, PMU_HP_SLEEP_VDDBAT_MODE, mode);
    REG_SET_BIT(PMU_VDDBAT_CFG_REG, PMU_VDDBAT_SW_UPDATE);
    const int64_t deadline = esp_timer_get_time() + VDDBAT_TIMEOUT_US;
    while (vddbat_mode() != mode) {
        if (esp_timer_get_time() > deadline) {
            printf("FAILED: battery switch: asked for mode %" PRIu32 ", still in %" PRIu32 "\n",
                   mode, vddbat_mode());
            return;
        }
    }
    printf("MODE %" PRIu32 "\n", vddbat_mode());
}

static void measure_frequency(void)
{
    const uint64_t first_tick = rtc_time_get();
    const int64_t start_us = esp_timer_get_time();
    vTaskDelay(pdMS_TO_TICKS(FREQUENCY_MS));
    const uint64_t ticks = rtc_time_get() - first_tick;
    const int64_t us = esp_timer_get_time() - start_us;
    const double hz = ticks * 1e6 / us;
    printf("FREQUENCY hz=%.3f ppm=%.1f\n", hz, (hz / CRYSTAL_HZ - 1) * 1e6);
}

static void obey(int command)
{
    switch (command) {
    case 'a':
        set_vddbat_mode(VDDBAT_AUTOMATIC);
        break;
    case 'v':
        set_vddbat_mode(VDDBAT_MAIN);
        break;
    case 'm':
        REG_WRITE(STORE_REG, MARKER);
        printf("STORE %08" PRIx32 "\n", REG_READ(STORE_REG));
        break;
    case 'c':
        printf("COUNTER %" PRIu64 "\n", rtc_time_get());
        break;
    case 'f':
        measure_frequency();
        break;
    case 's':
        esp_restart();
    default:
        printf("FAILED: unknown command 0x%02x\n", command);
    }
}

void app_main(void)
{
    const state_t state = read_state(); // before anything here changes it
    start_console();
    printf("BOOT reason=%d source=%s counter=%" PRIu64 " store=%08" PRIx32 " mode=%" PRIu32 "\n",
           state.reason, state.crystal ? "xtal32k" : "other", state.counter, state.store,
           state.mode);
    while (true)
        obey(getchar());
}
