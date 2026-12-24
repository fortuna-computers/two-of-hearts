#include "video.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_clk_tree.h"
#include "esp_cpu.h"
#include "esp_err.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "wiring.h"

#define CYCLES_PER_US 400
#define CPU_HZ (CYCLES_PER_US * 1000000LL)
#define PIXEL_CLOCK_HZ 37125000
#define APLL_HZ (2 * PIXEL_CLOCK_HZ) // an even division, or the picture wobbles

// In CPU cycles. A pixel clock is not a whole number of them, so the division comes last.
// Signed, because evaluate_frame() compares them with differences that can be negative.
#define LINES_PERIOD(lines) ((int32_t)((lines) * LINE_TOTAL * CPU_HZ / PIXEL_CLOCK_HZ))
#define BUFFER_PERIOD LINES_PERIOD(BUFFER_LINES)
#define FRAME_PERIOD LINES_PERIOD(FRAME_TOTAL)
#define BUFFERS_PER_FRAME (SCREEN_H / BUFFER_LINES)
#define FRAME_MS 17 // rounded up

_Static_assert(SCREEN_H % BUFFER_LINES == 0, "the driver needs whole buffers in a frame");

// 960x540 at 60 Hz, half of the 1080p timing. Idle low makes both sync pulses positive.
static const esp_lcd_rgb_timing_t timing = {
    .pclk_hz = PIXEL_CLOCK_HZ,
    .h_res = SCREEN_W,
    .hsync_front_porch = 44,
    .hsync_pulse_width = 22,
    .hsync_back_porch = 74,
    .v_res = SCREEN_H,
    .vsync_front_porch = 2,
    .vsync_pulse_width = 3,
    .vsync_back_porch = 17,
    .flags = {.hsync_idle_low = 1, .vsync_idle_low = 1},
};

typedef struct {
    const uint8_t *indexes;
    uint16_t palette[PALETTE_SIZE];
    bool has_window;
    uint16_t window_palette[PALETTE_SIZE];
} view_t;

// The lookup reads one view while the next one is written to the other.
static view_t views[2];
static const view_t *current_view = &views[0];
static const view_t *volatile next_view = &views[0];
static SemaphoreHandle_t view_taken;

static esp_lcd_panel_handle_t panel;

// When each buffer of the current frame was filled, in CPU cycles.
static uint32_t starts[BUFFERS_PER_FRAME], ends[BUFFERS_PER_FRAME];
static int buffers_filled; // since the last VSYNC; can pass BUFFERS_PER_FRAME
static volatile int callback_core = -1;

// Where the first buffer filled after a VSYNC goes. The driver only counts the interrupts, so
// after a lost one this is no longer where it was at the start, and the picture is shifted.
static volatile int first_pos;
static int home_pos;

// Written by the VSYNC callback while `measuring`, and by its caller otherwise.
static video_stats_t stats;
static volatile bool measuring;

static bool succeeded(esp_err_t err, const char *what)
{
    if (err != ESP_OK)
        printf("FAILED: %s: %s\n", what, esp_err_to_name(err));
    return err == ESP_OK;
}

// Any run of pixels. The buffer and the framebuffer have the same alignment in it, so after
// a few single pixels both are at a whole word: then four pixels per turn, with one read of
// the framebuffer and two writes.
static inline __attribute__((always_inline)) void look_up(uint16_t *out, const uint8_t *in,
                                                          int pixels, const uint16_t *table)
{
    while (pixels > 0 && (uintptr_t)in % 4 != 0) {
        *out++ = table[*in++];
        pixels--;
    }
    const uint32_t *in_words = (const uint32_t *)in;
    uint32_t *out_words = (uint32_t *)out;
    int words = pixels / 4;
    for (int i = 0; i < words; i++) {
        uint32_t four = in_words[i];
        out_words[2 * i] = table[four & 0xFF] | (uint32_t)table[four >> 8 & 0xFF] << 16;
        out_words[2 * i + 1] = table[four >> 16 & 0xFF] | (uint32_t)table[four >> 24] << 16;
    }
    for (int i = words * 4; i < pixels; i++)
        out[i] = table[in[i]];
}

static inline __attribute__((always_inline)) void look_up_line(uint16_t *out, const uint8_t *in,
                                                               int y, const view_t *view)
{
    if (y < WINDOW_Y || y >= WINDOW_Y + WINDOW_H) {
        look_up(out, in, SCREEN_W, view->palette);
        return;
    }
    const int right = WINDOW_X + WINDOW_W;
    look_up(out, in, WINDOW_X, view->palette);
    look_up(out + WINDOW_X, in + WINDOW_X, WINDOW_W, view->window_palette);
    look_up(out + right, in + right, SCREEN_W - right, view->palette);
}

static IRAM_ATTR bool fill_buffer(esp_lcd_panel_handle_t source, void *buffer, int pos_px,
                                  int len_bytes, void *ctx)
{
    uint32_t start = esp_cpu_get_cycle_count();
    BaseType_t woken = pdFALSE;

    // The first lines of a frame are filled at the end of the one before, so this is where
    // a picture changes without tearing, not VSYNC.
    if (pos_px == 0 && current_view != next_view) {
        current_view = next_view;
        xSemaphoreGiveFromISR(view_taken, &woken);
    }
    const view_t *view = current_view;
    const uint8_t *in = view->indexes + pos_px;
    uint16_t *out = buffer;
    int pixels = len_bytes / sizeof(uint16_t);
    if (view->has_window) {
        for (int done = 0; done < pixels; done += SCREEN_W)
            look_up_line(out + done, in + done, (pos_px + done) / SCREEN_W, view);
    } else {
        look_up(out, in, pixels, view->palette);
    }

    if (buffers_filled == 0)
        first_pos = pos_px;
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

static IRAM_ATTR bool end_frame(esp_lcd_panel_handle_t source,
                                const esp_lcd_rgb_panel_event_data_t *event, void *ctx)
{
    if (measuring)
        evaluate_frame();
    buffers_filled = 0;
    return false;
}

static bool set_apll(void)
{
    uint32_t hz = 0;
    if (!succeeded(esp_clk_tree_src_set_freq_hz(SOC_MOD_CLK_APLL, APLL_HZ, &hz), "setting the APLL"))
        return false;
    printf("APLL: %" PRIu32 " Hz (want %d)\n", hz, APLL_HZ);
    return true;
}

static bool create_panel(void)
{
    if (!set_apll())
        return false;

    esp_lcd_rgb_panel_config_t config = {
        .clk_src = LCD_CLK_SRC_APLL,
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
    return succeeded(esp_lcd_new_rgb_panel(&config, &panel), "creating the RGB panel") &&
           succeeded(esp_lcd_rgb_panel_register_event_callbacks(panel, &callbacks, NULL),
                     "registering the RGB panel's callbacks") &&
           succeeded(esp_lcd_panel_reset(panel), "resetting the RGB panel") &&
           succeeded(esp_lcd_panel_init(panel), "starting the RGB panel");
}

static bool recreate_panel(void)
{
    if (!succeeded(esp_lcd_panel_del(panel), "deleting the RGB panel"))
        return false;
    buffers_filled = 0;
    return create_panel();
}

typedef struct {
    bool (*step)(void);
    TaskHandle_t caller;
    bool ok;
} job_t;

static void job_task(void *arg)
{
    job_t *job = arg;
    job->ok = job->step();
    xTaskNotifyGive(job->caller);
    vTaskDelete(NULL);
}

// The panel's interrupts belong to the core that creates it.
static bool run_on_video_core(bool (*step)(void))
{
    job_t job = {.step = step, .caller = xTaskGetCurrentTaskHandle()};
    if (xTaskCreatePinnedToCore(job_task, "video", 4096, &job, 5, NULL, VIDEO_CORE) != pdPASS) {
        printf("FAILED: no memory for the video task\n");
        return false;
    }
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    if (!job.ok)
        return false;

    // The first frames have two buffers too many, filled by the start itself.
    video_wait_frames(2);
    if (callback_core != VIDEO_CORE) {
        printf("FAILED: the lookup runs on core %d, not %d\n", callback_core, VIDEO_CORE);
        return false;
    }
    home_pos = first_pos;
    return true;
}

bool video_start(const uint8_t *framebuffer)
{
    views[0].indexes = framebuffer;
    view_taken = xSemaphoreCreateBinary();
    if (!view_taken) {
        printf("FAILED: no memory for the view's semaphore\n");
        return false;
    }
    if (!run_on_video_core(create_panel))
        return false;
    printf("video: started; the lookup runs on core %d, %d lines at a time\n", callback_core,
           BUFFER_LINES);
    return true;
}

bool video_restart(void)
{
    return run_on_video_core(recreate_panel);
}

// A copy of what is on the screen, to be changed and given to show_view(). The last change
// was taken before show_view() returned, so the other view is free.
static view_t *copy_view(void)
{
    view_t *view = current_view == &views[0] ? &views[1] : &views[0];
    *view = *current_view;
    return view;
}

static void show_view(const view_t *view)
{
    __atomic_thread_fence(__ATOMIC_RELEASE);
    next_view = view;
    if (xSemaphoreTake(view_taken, pdMS_TO_TICKS(1000)) != pdTRUE) {
        printf("FAILED: no frame took the new picture in 1 s\n");
        abort();
    }
}

void video_set_framebuffer(const uint8_t *framebuffer)
{
    view_t *view = copy_view();
    view->indexes = framebuffer;
    show_view(view);
}

void video_set_palette(const uint16_t colors[PALETTE_SIZE])
{
    view_t *view = copy_view();
    memcpy(view->palette, colors, sizeof(view->palette));
    show_view(view);
}

void video_set_window(const uint16_t colors[PALETTE_SIZE])
{
    view_t *view = copy_view();
    view->has_window = colors != NULL;
    if (colors)
        memcpy(view->window_palette, colors, sizeof(view->window_palette));
    show_view(view);
}

void video_wait_frames(int frames)
{
    // One tick more, because the current one is already running.
    vTaskDelay(pdMS_TO_TICKS(frames * FRAME_MS) + 2);
}

void video_begin_measure(void)
{
    // The frame being shown may have shared the memory with whatever the caller just did.
    video_wait_frames(2);
    stats = (video_stats_t){0};
    measuring = true;
}

video_stats_t video_end_measure(void)
{
    measuring = false;
    video_wait_frames(1);
    stats.lines_behind = ((home_pos - first_pos) / SCREEN_W + SCREEN_H) % SCREEN_H;
    return stats;
}

bool video_report(const video_stats_t *stats)
{
    printf("%" PRIu32 " frames, %" PRIu32 " lost, picture %d lines behind; ", stats->frames,
           stats->lost_frames, stats->lines_behind);
    if (stats->frames == 0) {
        printf("FAILED: no complete frame\n");
        return false;
    }
    double frame_work = (double)stats->work / stats->frames;
    printf("buffers: %" PRIu32 " late, %" PRIu32 " more over %d%%; worst %.1f us of %.1f, %.1f%% "
           "(frame %" PRIu32 ", buffer %d, started %.1f us late); %.1f%% of one core, %.2f cycles "
           "per pixel",
           stats->late_buffers, stats->close_buffers, MAX_USED_PERCENT,
           (double)stats->worst_used / CYCLES_PER_US, (double)BUFFER_PERIOD / CYCLES_PER_US,
           100.0 * stats->worst_used / BUFFER_PERIOD, stats->worst_frame, stats->worst_buffer,
           (double)stats->worst_late / CYCLES_PER_US, 100 * frame_work / FRAME_PERIOD,
           frame_work / (SCREEN_W * SCREEN_H));

    bool ok = stats->lost_frames == 0 && stats->late_buffers == 0 && stats->close_buffers == 0;
    printf("%s\n", ok ? "" : "; OVER THE LIMIT");
    return ok;
}
