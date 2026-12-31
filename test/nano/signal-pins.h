/* The signal of the video, read back on its own pins, so that no monitor is needed. For the tests, also after
 * a kernel crash: interrupts are left as they were. Not every test uses all of it. */
#ifndef TEST_SIGNAL_PINS_H
#define TEST_SIGNAL_PINS_H

#include "driver/gpio.h"
#include "esp_cpu.h"
#include "freertos/FreeRTOS.h"
#include "log.h"
#include "soc/gpio_reg.h"
#include "test.h"

#define HSYNC BIT64(5)
#define VSYNC BIT64(4)
#define COLOR_PINS 12
#define CYCLES_PER_US CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ

/* Bit 0 of the color first: blue, green, red. */
static const uint8_t color_pins[COLOR_PINS] = { 48, 47, 33, 32, 2, 27, 26, 23, 3, 22, 21, 20 };

typedef struct {
    uint16_t width, height;
    double line_khz, frame_hz;
    unsigned frame_lines;
    double visible; /* the part of the time with pixels */
    unsigned columns, rows;
} Expected;

static const Expected wide = { 960, 540, 33.75, 60.05, 562, 960.0 * 540 / (1100 * 562), 135, 36 };
static const Expected normal = { 800, 600, 37.88, 60.32, 628, 800.0 * 600 / (1056 * 628), 112, 40 };

static uint64_t read_pins(void)
{
    return (uint64_t)REG_READ(GPIO_IN1_REG) << 32 | REG_READ(GPIO_IN_REG);
}

/* The signal takes the pins as outputs; this only connects their input side too. */
static void listen(void)
{
    CHECK(gpio_input_enable(GPIO_NUM_4) == ESP_OK && gpio_input_enable(GPIO_NUM_5) == ESP_OK);
    for (int i = 0; i < COLOR_PINS; i++)
        CHECK(gpio_input_enable(color_pins[i]) == ESP_OK);
}

/* Two whole frames, with nothing in between, since HSYNC may last only 0.6 us. */
__attribute__((unused)) static void check_rates(const Expected *mode)
{
    const uint32_t limit = 100000 * CYCLES_PER_US;
    unsigned lines = 0, begun = 0;
    uint32_t first = 0, last = 0;

    UBaseType_t interrupts = portSET_INTERRUPT_MASK_FROM_ISR();
    uint32_t start = esp_cpu_get_cycle_count(), before = REG_READ(GPIO_IN_REG);
    while (begun < 3 && esp_cpu_get_cycle_count() - start < limit) {
        uint32_t now = REG_READ(GPIO_IN_REG), risen = now & ~before;
        before = now;
        if (risen & VSYNC) {
            last = esp_cpu_get_cycle_count();
            if (begun++ == 0)
                first = last;
        }
        if (risen & HSYNC && begun > 0 && begun < 3)
            lines++;
    }
    portCLEAR_INTERRUPT_MASK_FROM_ISR(interrupts);

    CHECK(begun == 3);
    double us = (double)(last - first) / CYCLES_PER_US;
    double khz = lines * 1000.0 / us, hz = 2 * 1e6 / us;
    log_info("test", "%ux%u: %u lines in two frames, %d Hz and %d mHz", mode->width, mode->height,
             lines, (int)(khz * 1000), (int)(hz * 1000));
    CHECK(lines + 1 >= 2 * mode->frame_lines && lines <= 2 * mode->frame_lines + 1);
    CHECK(khz > mode->line_khz * 0.99 && khz < mode->line_khz * 1.01);
    CHECK(hz > mode->frame_hz * 0.99 && hz < mode->frame_hz * 1.01);
}

/* With so much of the time in this color, 0x0RGB, and the rest black: its pins are high in that part,
 * the others never, and none during a sync. The syncs are read just before the colors: these may come
 * after the pulse, but still in the time without pixels that follows it. */
__attribute__((unused))
static bool shows_part(const Expected *mode, unsigned color, double visible)
{
    const uint32_t two_frames = (uint32_t)(2e6 / mode->frame_hz * CYCLES_PER_US);
    unsigned samples = 0, in_sync = 0, high_in_sync = 0, high[COLOR_PINS] = { 0 };

    uint32_t start = esp_cpu_get_cycle_count();
    while (esp_cpu_get_cycle_count() - start < two_frames) {
        UBaseType_t interrupts = portSET_INTERRUPT_MASK_FROM_ISR();
        uint64_t before = read_pins(), pins = read_pins();
        portCLEAR_INTERRUPT_MASK_FROM_ISR(interrupts);
        bool sync = before & (HSYNC | VSYNC);
        samples++;
        in_sync += sync;
        for (int i = 0; i < COLOR_PINS; i++) {
            bool level = pins >> color_pins[i] & 1;
            high[i] += level;
            high_in_sync += level && sync;
        }
    }

    bool good = in_sync > 0 && high_in_sync == 0;
    for (int i = 0; i < COLOR_PINS; i++) {
        double part = (double)high[i] / samples;
        double wanted = color >> i & 1 ? visible : 0;
        good = good && (wanted == 0 ? high[i] == 0 : part > wanted - 0.02 && part < wanted + 0.02);
    }
    if (!good)
        log_info("test", "%ux%u, color %03x: %u samples, %u in a sync, %u times high there; B0 %u, "
                 "G0 %u, R0 %u, R3 %u", mode->width, mode->height, color, samples, in_sync,
                 high_in_sync, high[0], high[4], high[8], high[11]);
    return good;
}

/* The whole picture in one color. */
__attribute__((unused)) static bool shows(const Expected *mode, unsigned color)
{
    return shows_part(mode, color, mode->visible);
}

#endif
