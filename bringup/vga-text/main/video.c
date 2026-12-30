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
#define MAX_BUFFERS_PER_FRAME (MAX_SCREEN_H / BUFFER_LINES)
#define FRAME_MS 17 // rounded up
#define BLINK_FRAMES 30 // the cursor's, on and then off

// Idle low makes both sync pulses positive. The APLL's division is even, or the picture wobbles.
const signal_t signals[SIGNAL_COUNT] = {
    [WIDE_SIGNAL] = {
        .name = "960x540",
        .clock = LCD_CLK_SRC_APLL,
        .apll_hz = 2 * 37125000,
        .timing = {
            .pclk_hz = 37125000,
            .h_res = 960,
            .hsync_front_porch = 44,
            .hsync_pulse_width = 22,
            .hsync_back_porch = 74,
            .v_res = 540,
            .vsync_front_porch = 2,
            .vsync_pulse_width = 3,
            .vsync_back_porch = 17,
            .flags = {.hsync_idle_low = 1, .vsync_idle_low = 1},
        },
    },
    [VESA_SIGNAL] = {
        .name = "800x600",
        .clock = LCD_CLK_SRC_PLL160M,
        .timing = {
            .pclk_hz = 40000000,
            .h_res = 800,
            .hsync_front_porch = 40,
            .hsync_pulse_width = 128,
            .hsync_back_porch = 88,
            .v_res = 600,
            .vsync_front_porch = 1,
            .vsync_pulse_width = 4,
            .vsync_back_porch = 23,
            .flags = {.hsync_idle_low = 1, .vsync_idle_low = 1},
        },
    },
};

int signal_line_total(const signal_t *signal)
{
    const esp_lcd_rgb_timing_t *t = &signal->timing;
    return t->h_res + t->hsync_front_porch + t->hsync_pulse_width + t->hsync_back_porch;
}

int signal_frame_total(const signal_t *signal)
{
    const esp_lcd_rgb_timing_t *t = &signal->timing;
    return t->v_res + t->vsync_front_porch + t->vsync_pulse_width + t->vsync_back_porch;
}

// The signal in use, and what the callbacks need of it. Changes only while there is no panel.
// The periods are in CPU cycles, and signed because evaluate_frame() compares them with
// differences that can be negative.
static const signal_t *signal;
static int screen_w, screen_h;
static int buffers_per_frame;
static int32_t buffer_period, frame_period;

typedef struct {
    const uint8_t *indexes;
    uint16_t palette[PALETTE_SIZE];
    const text_t *text; // shown in place of the picture, if not NULL
} view_t;

// The lookup reads one view while the next one is written to the other.
static view_t views[2];
static const view_t *current_view = &views[0];
static const view_t *volatile next_view = &views[0];
static SemaphoreHandle_t view_taken;

static esp_lcd_panel_handle_t panel;

// When each buffer of the current frame was filled, in CPU cycles.
static uint32_t starts[MAX_BUFFERS_PER_FRAME], ends[MAX_BUFFERS_PER_FRAME];
static int buffers_filled; // since the last VSYNC; can pass buffers_per_frame
static volatile int callback_core = -1;
static uint32_t frame_number; // counted where a frame's first buffer is filled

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

static inline __attribute__((always_inline)) void make_lines(uint16_t *out, int y, int count,
                                                             const text_t *text)
{
    bool cursor_lit = frame_number / BLINK_FRAMES % 2 == 0;
    for (int i = 0; i < count; i++)
        text_make_line(text, y + i, cursor_lit, out + i * text->width);
}

static IRAM_ATTR bool fill_buffer(esp_lcd_panel_handle_t source, void *buffer, int pos_px,
                                  int len_bytes, void *ctx)
{
    uint32_t start = esp_cpu_get_cycle_count();
    BaseType_t woken = pdFALSE;

    // The first lines of a frame are filled at the end of the one before, so this is where
    // a picture changes without tearing, not VSYNC.
    if (pos_px == 0) {
        frame_number++;
        if (current_view != next_view) {
            current_view = next_view;
            xSemaphoreGiveFromISR(view_taken, &woken);
        }
    }
    const view_t *view = current_view;
    int pixels = len_bytes / sizeof(uint16_t);
    if (view->text)
        make_lines(buffer, pos_px / screen_w, pixels / screen_w, view->text);
    else
        look_up(buffer, view->indexes + pos_px, pixels, view->palette);

    if (buffers_filled == 0)
        first_pos = pos_px;
    if (buffers_filled < MAX_BUFFERS_PER_FRAME) {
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
    if (buffers_filled != buffers_per_frame) {
        stats.lost_frames++;
        return;
    }
    stats.frames++;
    int32_t reference = 0;
    for (int k = 1; k < buffers_per_frame; k++) {
        int32_t start = (int32_t)(starts[k] - starts[0]) - k * buffer_period;
        if (start < reference)
            reference = start;
    }
    for (int k = 0; k < buffers_per_frame; k++) {
        uint32_t used = (int32_t)(ends[k] - starts[0]) - k * buffer_period - reference;
        if (used > buffer_period)
            stats.late_buffers++;
        else if (used > buffer_period / 100 * MAX_USED_PERCENT)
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
    if (!succeeded(esp_clk_tree_src_set_freq_hz(SOC_MOD_CLK_APLL, signal->apll_hz, &hz),
                   "setting the APLL"))
        return false;
    if (hz != signal->apll_hz)
        printf("APLL: %" PRIu32 " Hz, not %" PRIu32 "\n", hz, signal->apll_hz);
    return true;
}

static bool create_panel(void)
{
    if (signal->clock == LCD_CLK_SRC_APLL && !set_apll())
        return false;

    esp_lcd_rgb_panel_config_t config = {
        .clk_src = signal->clock,
        .timings = signal->timing,
        .data_width = 16,
        // Only means 16 bits per pixel, sent unchanged: ours are 0x0RGB.
        .in_color_format = LCD_COLOR_FMT_RGB565,
        .bounce_buffer_size_px = screen_w * BUFFER_LINES,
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

static const signal_t *wanted_signal; // of recreate_panel()

// Shows the picture: a text is made for one size, and in another it would pass the buffers' end.
static void use_signal(const signal_t *new_signal)
{
    signal = new_signal;
    screen_w = signal->timing.h_res;
    screen_h = signal->timing.v_res;
    buffers_per_frame = screen_h / BUFFER_LINES;
    int64_t line_total = signal_line_total(signal);
    buffer_period = BUFFER_LINES * line_total * CPU_HZ / signal->timing.pclk_hz;
    frame_period = signal_frame_total(signal) * line_total * CPU_HZ / signal->timing.pclk_hz;
    views[0].text = NULL;
    views[1].text = NULL;
}

static bool recreate_panel(void)
{
    if (!succeeded(esp_lcd_panel_del(panel), "deleting the RGB panel"))
        return false;
    buffers_filled = 0;
    use_signal(wanted_signal);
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

bool video_start(const signal_t *first_signal, const uint8_t *framebuffer)
{
    use_signal(first_signal);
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

bool video_restart(const signal_t *new_signal)
{
    wanted_signal = new_signal;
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

void video_set_palette(const uint16_t colors[PALETTE_SIZE])
{
    view_t *view = copy_view();
    memcpy(view->palette, colors, sizeof(view->palette));
    show_view(view);
}

void video_show_text(const text_t *text)
{
    view_t *view = copy_view();
    view->text = text;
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
    stats.lines_behind = ((home_pos - first_pos) / screen_w + screen_h) % screen_h;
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
           (double)stats->worst_used / CYCLES_PER_US, (double)buffer_period / CYCLES_PER_US,
           100.0 * stats->worst_used / buffer_period, stats->worst_frame, stats->worst_buffer,
           (double)stats->worst_late / CYCLES_PER_US, 100 * frame_work / frame_period,
           frame_work / (screen_w * screen_h));

    bool ok = stats->lost_frames == 0 && stats->late_buffers == 0 && stats->close_buffers == 0;
    printf("%s\n", ok ? "" : "; OVER THE LIMIT");
    return ok;
}
