#include "video.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_cpu.h"
#include "esp_err.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "wiring.h"

#define CYCLES_PER_US 400
#define CYCLES_PER_PIXEL_CLOCK 10 // 400 MHz over 40 MHz
#define BUFFER_PERIOD (BUFFER_LINES * LINE_TOTAL * CYCLES_PER_PIXEL_CLOCK)
#define FRAME_PERIOD (FRAME_TOTAL * LINE_TOTAL * CYCLES_PER_PIXEL_CLOCK)
#define BUFFERS_PER_FRAME (SCREEN_H / BUFFER_LINES)
#define FRAME_MS 17 // rounded up

_Static_assert(SCREEN_H % BUFFER_LINES == 0, "the driver needs whole buffers in a frame");

// VESA 800x600 at 60 Hz. Idle low makes both sync pulses positive.
static const esp_lcd_rgb_timing_t timing = {
    .pclk_hz = 40000000,
    .h_res = SCREEN_W,
    .hsync_front_porch = 40,
    .hsync_pulse_width = 128,
    .hsync_back_porch = 88,
    .v_res = SCREEN_H,
    .vsync_front_porch = 1,
    .vsync_pulse_width = 4,
    .vsync_back_porch = 23,
    .flags = {.hsync_idle_low = 1, .vsync_idle_low = 1},
};

static const uint8_t *indexes;

// The lookup reads one table while the next palette is written to the other.
static uint16_t tables[2][PALETTE_SIZE];
static const uint16_t *current_table = tables[0];
static const uint16_t *volatile next_table = tables[0];
static SemaphoreHandle_t table_taken;

// When each buffer of the current frame was filled, in CPU cycles.
static uint32_t starts[BUFFERS_PER_FRAME], ends[BUFFERS_PER_FRAME];
static int buffers_filled; // since the last VSYNC; can pass BUFFERS_PER_FRAME
static volatile int callback_core = -1;

typedef struct {
    uint32_t frames; // complete ones
    uint32_t lost_frames;
    uint32_t late_buffers;
    uint32_t close_buffers; // in time, but over MAX_USED_PERCENT
    uint32_t worst_used;    // cycles
    uint32_t worst_late;    // how much of that it lost by starting late
    uint32_t worst_frame;   // the complete frame it was in, from 1
    int worst_buffer;
    uint64_t work;          // cycles
} stats_t;

// Written by the VSYNC callback while `measuring`, and by video_measure() otherwise.
static stats_t stats;
static volatile bool measuring;

static bool succeeded(esp_err_t err, const char *what)
{
    if (err != ESP_OK)
        printf("FAILED: %s: %s\n", what, esp_err_to_name(err));
    return err == ESP_OK;
}

// Four pixels per turn: one read of the framebuffer, two writes.
static inline __attribute__((always_inline)) void look_up(uint32_t *out, const uint32_t *in,
                                                          int pixels, const uint16_t *table)
{
    for (int i = 0; i < pixels / 4; i++) {
        uint32_t four = in[i];
        out[2 * i] = table[four & 0xFF] | (uint32_t)table[four >> 8 & 0xFF] << 16;
        out[2 * i + 1] = table[four >> 16 & 0xFF] | (uint32_t)table[four >> 24] << 16;
    }
}

static IRAM_ATTR bool fill_buffer(esp_lcd_panel_handle_t panel, void *buffer, int pos_px,
                                  int len_bytes, void *ctx)
{
    uint32_t start = esp_cpu_get_cycle_count();
    BaseType_t woken = pdFALSE;

    // The first lines of a frame are filled at the end of the one before, so this is where
    // a palette changes without tearing, not VSYNC.
    if (pos_px == 0 && current_table != next_table) {
        current_table = next_table;
        xSemaphoreGiveFromISR(table_taken, &woken);
    }
    look_up(buffer, (const uint32_t *)(indexes + pos_px), len_bytes / sizeof(uint16_t),
            current_table);

    if (buffers_filled < BUFFERS_PER_FRAME) {
        starts[buffers_filled] = start;
        ends[buffers_filled] = esp_cpu_get_cycle_count();
    }
    buffers_filled++;
    callback_core = xPortGetCoreID();
    return woken;
}

// Every time is relative to the buffer's own turn, k periods after the first one. The
// smallest start is the reference, so that starting late counts as time used.
static IRAM_ATTR void evaluate_frame(void)
{
    if (buffers_filled != BUFFERS_PER_FRAME) {
        stats.lost_frames++;
        return;
    }
    stats.frames++;
    int32_t reference = 0;
    for (int k = 1; k < BUFFERS_PER_FRAME; k++) {
        int32_t start = (int32_t)(starts[k] - starts[0]) - k * BUFFER_PERIOD;
        if (start < reference)
            reference = start;
    }
    for (int k = 0; k < BUFFERS_PER_FRAME; k++) {
        uint32_t used = (int32_t)(ends[k] - starts[0]) - k * BUFFER_PERIOD - reference;
        if (used > BUFFER_PERIOD)
            stats.late_buffers++;
        else if (used > BUFFER_PERIOD / 100 * MAX_USED_PERCENT)
            stats.close_buffers++;
        if (used > stats.worst_used) {
            stats.worst_used = used;
            stats.worst_late = used - (ends[k] - starts[k]);
            stats.worst_frame = stats.frames;
            stats.worst_buffer = k;
        }
        stats.work += ends[k] - starts[k];
    }
}

static IRAM_ATTR bool end_frame(esp_lcd_panel_handle_t panel,
                                const esp_lcd_rgb_panel_event_data_t *event, void *ctx)
{
    if (measuring)
        evaluate_frame();
    buffers_filled = 0;
    return false;
}

static bool create_panel(void)
{
    esp_lcd_rgb_panel_config_t config = {
        .clk_src = LCD_CLK_SRC_PLL160M,
        .timings = timing,
        .data_width = 16,
        // Only means 16 bits per pixel, sent unchanged: ours are 0x0RGB.
        .in_color_format = LCD_COLOR_FMT_RGB565,
        .bounce_buffer_size_px = SCREEN_W * BUFFER_LINES,
        .hsync_gpio_num = HSYNC_GPIO,
        .vsync_gpio_num = VSYNC_GPIO,
        .de_gpio_num = GPIO_NUM_NC,
        .pclk_gpio_num = GPIO_NUM_NC,
        .disp_gpio_num = GPIO_NUM_NC,
        .flags.no_fb = 1,
    };
    // The caller connects these, with route_colors().
    for (int i = 0; i < ESP_LCD_RGB_BUS_WIDTH_MAX; i++)
        config.data_gpio_nums[i] = GPIO_NUM_NC;
    const esp_lcd_rgb_panel_event_callbacks_t callbacks = {
        .on_vsync = end_frame,
        .on_bounce_empty = fill_buffer,
    };

    // Starting the panel already fills both buffers, so the callbacks come before.
    esp_lcd_panel_handle_t panel;
    return succeeded(esp_lcd_new_rgb_panel(&config, &panel), "creating the RGB panel") &&
           succeeded(esp_lcd_rgb_panel_register_event_callbacks(panel, &callbacks, NULL),
                     "registering the RGB panel's callbacks") &&
           succeeded(esp_lcd_panel_reset(panel), "resetting the RGB panel") &&
           succeeded(esp_lcd_panel_init(panel), "starting the RGB panel");
}

typedef struct {
    TaskHandle_t caller;
    bool ok;
} creation_t;

static void create_panel_task(void *arg)
{
    creation_t *creation = arg;
    creation->ok = create_panel();
    xTaskNotifyGive(creation->caller);
    vTaskDelete(NULL);
}

bool video_start(const uint8_t *framebuffer)
{
    indexes = framebuffer;
    table_taken = xSemaphoreCreateBinary();
    if (!table_taken) {
        printf("FAILED: no memory for the palette's semaphore\n");
        return false;
    }

    // The panel's interrupts belong to the core that creates it.
    creation_t creation = {.caller = xTaskGetCurrentTaskHandle()};
    if (xTaskCreatePinnedToCore(create_panel_task, "video", 4096, &creation, 5, NULL,
                                VIDEO_CORE) != pdPASS) {
        printf("FAILED: no memory for the video task\n");
        return false;
    }
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    if (!creation.ok)
        return false;

    // The first frames have two buffers too many, filled by the start itself.
    video_wait_frames(2);
    if (callback_core != VIDEO_CORE) {
        printf("FAILED: the lookup runs on core %d, not %d\n", callback_core, VIDEO_CORE);
        return false;
    }
    printf("video: started; the lookup runs on core %d, %d lines at a time\n", callback_core,
           BUFFER_LINES);
    return true;
}

void video_set_palette(const uint16_t colors[PALETTE_SIZE])
{
    // The last change was taken before this function returned: the other table is free.
    uint16_t *table = current_table == tables[0] ? tables[1] : tables[0];
    memcpy(table, colors, sizeof(tables[0]));
    __atomic_thread_fence(__ATOMIC_RELEASE);
    next_table = table;
    if (xSemaphoreTake(table_taken, pdMS_TO_TICKS(1000)) != pdTRUE) {
        printf("FAILED: no frame took the new palette in 1 s\n");
        abort();
    }
}

void video_wait_frames(int frames)
{
    // One tick more, because the current one is already running.
    vTaskDelay(pdMS_TO_TICKS(frames * FRAME_MS) + 2);
}

bool video_measure(int seconds)
{
    // The frame being shown may have shared the memory with whatever the caller just did.
    video_wait_frames(2);
    stats = (stats_t){0};
    measuring = true;
    vTaskDelay(pdMS_TO_TICKS(seconds * 1000));
    measuring = false;
    video_wait_frames(1);

    printf("frames: %" PRIu32 " complete, %" PRIu32 " lost\n", stats.frames, stats.lost_frames);
    if (stats.frames == 0) {
        printf("FAILED: no complete frame\n");
        return false;
    }
    printf("buffers: %" PRIu32 " late, %" PRIu32 " more over %d%% of their time\n",
           stats.late_buffers, stats.close_buffers, MAX_USED_PERCENT);
    printf("worst time used: %.1f us of %.1f, %.1f%% (frame %" PRIu32 ", buffer %d, started "
           "%.1f us late)\n",
           (double)stats.worst_used / CYCLES_PER_US, (double)BUFFER_PERIOD / CYCLES_PER_US,
           100.0 * stats.worst_used / BUFFER_PERIOD, stats.worst_frame, stats.worst_buffer,
           (double)stats.worst_late / CYCLES_PER_US);
    double frame_work = (double)stats.work / stats.frames;
    printf("cost: %.1f%% of one core, %.2f cycles per pixel, without entering and leaving "
           "the interrupt\n",
           100 * frame_work / FRAME_PERIOD, frame_work / (SCREEN_W * SCREEN_H));

    bool ok = stats.lost_frames == 0 && stats.late_buffers == 0 && stats.close_buffers == 0;
    if (!ok)
        printf("FAILED: a frame was lost or a buffer was not ready within %d%% of its time\n",
               MAX_USED_PERCENT);
    return ok;
}
