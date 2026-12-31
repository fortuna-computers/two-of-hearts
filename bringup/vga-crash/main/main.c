// After a kernel crash, can the video start again with registers only, and then go on with no CPU
// and no interrupt? Crashes many times on purpose, at random moments of the frame, starts the video
// again with crash-video.c, checks the signal at the pins, and resets the board for the next time.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_cpu.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_ldo_regulator.h"
#include "esp_private/system_internal.h"
#include "esp_random.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "checks.h"
#include "crash-video.h"
#include "pages.h"
#include "text.h"
#include "video.h"
#include "wiring.h"

#define CYCLES_PER_US 400
#define FRAME_US 16667
#define OTHER_SIZE (1024 * 1024) // well past the L2 cache
#define STACK_SIZE 8192

// A palette entry is 0x0RGB, and lines[] goes from R3 to B0.
static const routing_t palette_routing = {11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0};

/* ---- The crashes, one per start of the board ---- */

#define CRASHES_CORE_0 20
#define CRASHES_CORE_1 5
#define CRASHES_PER_SIGNAL (CRASHES_CORE_0 + CRASHES_CORE_1)
#define CRASHES (SIGNAL_COUNT * CRASHES_PER_SIGNAL)

typedef struct {
    signal_id_t signal;
    int core;   // the one that crashes and goes on
    bool long_; // also what takes more than a minute
} crash_t;

static crash_t crash_number(int number)
{
    int in_signal = number % CRASHES_PER_SIGNAL;
    return (crash_t){
        .signal = number / CRASHES_PER_SIGNAL,
        .core = in_signal < CRASHES_CORE_0 ? 0 : 1,
        .long_ = in_signal == 0,
    };
}

// Kept while the board resets itself.
static RTC_NOINIT_ATTR struct {
    int next;
    int failed;
} progress;

static uint8_t *picture; // the framebuffer that the mode had
static uint8_t *other;   // for reading

/* ---- After the crash: one core, no interrupts, no FreeRTOS ---- */

/* IDF has it (esp_system/panic.c), but in no header. */
void esp_panic_handler_disable_timg_wdts(void);

// As threads_freeze of platform/nano/thread.c.
static void freeze(void)
{
    (void)portSET_INTERRUPT_MASK_FROM_ISR();
    esp_cpu_stall(!esp_cpu_get_core_id());
    esp_panic_handler_disable_timg_wdts();
}

static void write_nonstop(uint32_t seconds, size_t size)
{
    uint32_t pictures = 0;
    for (uint32_t tenths = 0; tenths < seconds * 10; tenths++) {
        uint32_t start = esp_cpu_get_cycle_count();
        while (esp_cpu_get_cycle_count() - start < 100000 * CYCLES_PER_US) {
            memset(picture, pictures++, size);
            crash_video_write_back(picture, size);
        }
    }
    esp_rom_printf("  wrote the picture %d times in %d s\n", pictures, seconds);
}

static void read_nonstop(uint32_t seconds)
{
    uint32_t megabytes = 0;
    for (uint32_t tenths = 0; tenths < seconds * 10; tenths++) {
        uint32_t start = esp_cpu_get_cycle_count();
        while (esp_cpu_get_cycle_count() - start < 100000 * CYCLES_PER_US) {
            for (int i = 0; i < OTHER_SIZE; i += sizeof(uint32_t))
                (void)*(volatile uint32_t *)(other + i);
            megabytes++;
        }
    }
    esp_rom_printf("  read %d MB in %d s\n", megabytes, seconds);
}

static bool check_long(const signal_t *signal, size_t size)
{
    wait_us(60 * 1000000);
    bool ok = check_place(signal, picture, "after 60 s");
    write_nonstop(10, size);
    ok = check_place(signal, picture, "after writing") && ok;
    read_nonstop(10);
    // Only to be known.
    if (!check_place(signal, picture, "after reading"))
        esp_rom_printf("  (not required)\n");
    return ok;
}

static _Noreturn void stop(const char *what)
{
    esp_rom_printf("FAILED: %s\nRESULT: failed\n", what);
    for (;;)
        ;
}

static _Noreturn void end(bool ok)
{
    progress.failed += !ok;
    progress.next++;
    if (progress.next == CRASHES) {
        esp_rom_printf("%d crashes, %d failed\nRESULT: %s\n", CRASHES, progress.failed,
                       progress.failed ? "failed" : "ok");
        for (;;)
            ;
    }
    esp_rom_delay_us(20000); // for the text to leave the UART
    esp_restart_noos();
}

static void crash_task(void *arg)
{
    const crash_t crash = crash_number(progress.next);
    const signal_t *signal = &signals[crash.signal];
    const size_t size = signal->timing.h_res * signal->timing.v_res;
    const uint32_t moment_us = esp_random() % FRAME_US;

    if (!checks_init() || !wait_vsync())
        stop("no signal before the crash");
    esp_rom_delay_us(moment_us);
    freeze();

    memset(picture, 0, size);
    uint32_t start = esp_cpu_get_cycle_count();
    const char *problem = crash_video_start(picture, size);
    uint32_t took = esp_cpu_get_cycle_count() - start;
    esp_rom_printf("crash %d of %d: %s, core %d, %d us after VSYNC; restarted in %d us\n",
                   progress.next + 1, CRASHES, signal->name, crash.core, moment_us,
                   took / CYCLES_PER_US);
    if (problem)
        stop(problem);
    bool ok = check_place(signal, picture, "at once");
    ok = check_colors(signal, picture) && ok;
    ok = check_sees_shift(signal, picture) && ok;
    if (crash.long_)
        ok = check_long(signal, size) && ok;
    end(ok);
}

/* ---- Before the crash ---- */

// GPIO 47 and 48 (B1 and B0) take their supply from here.
static bool power_blue_pins(void)
{
    const esp_ldo_channel_config_t config = {.chan_id = 4, .voltage_mv = 3300};
    esp_ldo_channel_handle_t ldo;
    esp_err_t err = esp_ldo_acquire_channel(&config, &ldo);
    if (err != ESP_OK)
        printf("FAILED: LDO 4 at 3.3 V: %s\n", esp_err_to_name(err));
    return err == ESP_OK;
}

static bool allocate(text_memory_t *memory)
{
    picture = heap_caps_aligned_alloc(CRASH_VIDEO_ALIGNMENT, MAX_SCREEN_W * MAX_SCREEN_H,
                                      MALLOC_CAP_SPIRAM);
    other = heap_caps_aligned_calloc(CRASH_VIDEO_ALIGNMENT, 1, OTHER_SIZE, MALLOC_CAP_SPIRAM);
    if (!picture || !other) {
        printf("FAILED: no memory for the pictures\n");
        return false;
    }
    memset(picture, 0, MAX_SCREEN_W * MAX_SCREEN_H);
    return text_init() && text_allocate(memory, MAX_SCREEN_W, MAX_SCREEN_H,
                                        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

static bool show_text(const signal_t *signal, const text_memory_t *memory)
{
    static text_t text;
    if (!video_start(signal, picture))
        return false;
    route_colors(palette_routing);
    for (int i = 0; i < ALL_LINES; i++)
        ESP_ERROR_CHECK(gpio_input_enable(lines[i].gpio));
    text_open(&text, memory, signal->timing.h_res, signal->timing.v_res);
    draw_full_page(&text, "Before the crash");
    video_show_text(&text);
    return true;
}

// Only a reset of its own goes on with the next crash; one from outside begins again.
static bool begin(void)
{
    esp_reset_reason_t reason = esp_reset_reason();
    if (reason == ESP_RST_SW)
        return true;
    if (reason != ESP_RST_POWERON) {
        printf("FAILED: the board was reset by itself, reason %d\n", reason);
        return false;
    }
    progress.next = 0;
    progress.failed = 0;
    return true;
}

void app_main(void)
{
    static text_memory_t memory;
    // Each step needs the one before; above all, no video on shorted lines.
    if (!(begin() && power_blue_pins() && check_wiring() && allocate(&memory) &&
          show_text(&signals[crash_number(progress.next).signal], &memory)) ||
        xTaskCreatePinnedToCore(crash_task, "crash", STACK_SIZE, NULL, 5, NULL,
                                crash_number(progress.next).core) != pdPASS)
        printf("RESULT: failed\n");
}
