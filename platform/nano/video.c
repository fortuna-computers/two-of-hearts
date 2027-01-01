/* IDF's driver of the RGB panel, without a framebuffer: its DMA sends two small buffers in turns, and
 * each time one was sent, we fill it with the next lines. The signals and how much time they leave
 * were measured by bringup/vga-wide-palette and vga-text (.claude/modules/kernel/video.md). */
#include "video.h"

#include <stdatomic.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_clk_tree.h"
#include "esp_cpu.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "log.h"
#include "text-lines.h"

#define CORE 1
#define STACK 4096
#define TASK_PRIORITY 5 /* nothing else runs there */

#define HSYNC_PIN GPIO_NUM_5
#define VSYNC_PIN GPIO_NUM_4
#define COLOR_PINS 12

#define BUFFER_LINES 10
#define MOST_BUFFERS (600 / BUFFER_LINES) /* in a frame */
#define CPU_HZ (CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ * 1000000ll)

/* The start fills two buffers too many, and a new picture was drawn while the first ones went by. */
#define SETTLE_FRAMES 2
#define SHIFTED_FRAMES 2 /* in a row, before it counts as shifted */
#define START_MS 100
#define BLINK_FRAMES 30 /* half a second */
#define NOT_RUNNING (-1)

/* Bit 0 of the color first: B0 to B3, G0 to G3, R0 to R3. */
static const gpio_num_t color_pins[COLOR_PINS] = {
    GPIO_NUM_48, GPIO_NUM_47, GPIO_NUM_33, GPIO_NUM_32, GPIO_NUM_2,  GPIO_NUM_27,
    GPIO_NUM_26, GPIO_NUM_23, GPIO_NUM_3,  GPIO_NUM_22, GPIO_NUM_21, GPIO_NUM_20,
};

typedef struct {
    lcd_clock_source_t clock;
    uint32_t apll_hz; /* only for the APLL */
    esp_lcd_rgb_timing_t timing;
} Signal;

/* Idle low makes both sync pulses positive. The pixel clock is an even division of its source, or the
 * pixels' edges move from line to line. */
static const Signal signals[] = {
    /* Half of the timing of 1920x1080. */
    [VIDEO_960X540] = {
        .clock = LCD_CLK_SRC_APLL,
        .apll_hz = 2 * 37125000,
        .timing = { .pclk_hz = 37125000,
                    .h_res = 960, .hsync_front_porch = 44, .hsync_pulse_width = 22,
                    .hsync_back_porch = 74,
                    .v_res = 540, .vsync_front_porch = 2, .vsync_pulse_width = 3,
                    .vsync_back_porch = 17,
                    .flags = { .hsync_idle_low = 1, .vsync_idle_low = 1 } },
    },
    /* VESA's. */
    [VIDEO_800X600] = {
        .clock = LCD_CLK_SRC_PLL160M,
        .timing = { .pclk_hz = 40000000,
                    .h_res = 800, .hsync_front_porch = 40, .hsync_pulse_width = 128,
                    .hsync_back_porch = 88,
                    .v_res = 600, .vsync_front_porch = 1, .vsync_pulse_width = 4,
                    .vsync_back_porch = 23,
                    .flags = { .hsync_idle_low = 1, .vsync_idle_low = 1 } },
    },
};

/* What can only change at the start of a frame. */
typedef struct {
    const uint8_t *picture;
    TextGrid text;   /* shown in place of the picture, unless it isn't open */
    unsigned placed; /* the frame at which its cursor was */
} Look;

static esp_lcd_panel_handle_t panel; /* NULL: no signal */
static const Signal *signal_now;     /* of the panel, or of the one being created */
static atomic_int running = NOT_RUNNING; /* the VideoSignal, set last and cleared first */
static unsigned buffers_per_frame;
static int32_t buffer_cycles; /* the time that a buffer has. Signed, for end_frame's differences */

static uint16_t *palette; /* in the PSRAM; programs write there too */
/* Only the interrupts use them. The colors are the palette's, in the internal memory. */
static Look shown;
static uint16_t shown_colors[VIDEO_COLORS];
static atomic_uint frame;
static _Atomic(Thread *) listener;

/* Of the frame that is being sent; only the interrupts use them. In cycles of the processor. */
static uint32_t starts[MOST_BUFFERS], ends[MOST_BUFFERS];
static unsigned filled; /* since the last VSYNC; can pass buffers_per_frame */
/* Where the first buffer filled after a VSYNC goes, in pixels. IDF's driver only counts its
 * interrupts, so after a lost one this is another place than at the start, and so is the picture. */
static int first_place;

/* What the interrupts share with the calls. */
static IrqLock video_lock;
static Look next;
static bool changed; /* next isn't shown yet */
static bool picture_changed; /* and not only its text */
static VideoCounts counts;
static unsigned settling; /* frames that don't count yet */
static int usual_place;   /* of first_place, or -1: not known yet */
static unsigned shifted_frames;

/* ---- The interrupts, on core 1 ---- */

/* Any run of pixels. The buffer and the picture have the same alignment in it, so after a few single
 * pixels both are at a whole word: then four pixels per turn, with one read of the picture, which is
 * in the PSRAM, and two writes. */
static inline __attribute__((always_inline)) void look_up(uint16_t *out, const uint8_t *in,
                                                          unsigned pixels, const uint16_t *colors)
{
    for (; pixels > 0 && (uintptr_t)in % 4 != 0; pixels--)
        *out++ = colors[*in++];

    const uint32_t *in_words = (const uint32_t *)in;
    uint32_t *out_words = (uint32_t *)out;
    unsigned words = pixels / 4;

    for (unsigned i = 0; i < words; i++) {
        uint32_t four = in_words[i];
        out_words[2 * i] = colors[four & 0xff] | (uint32_t)colors[four >> 8 & 0xff] << 16;
        out_words[2 * i + 1] = colors[four >> 16 & 0xff] | (uint32_t)colors[four >> 24] << 16;
    }
    for (unsigned i = words * 4; i < pixels; i++)
        out[i] = colors[in[i]];
}

/* The frame counts from here on, in the same lock: who changes something and then sees another number
 * knows that it was taken. The colors are read after it, so that they have all that was written before;
 * outside the lock, as the PSRAM may take its time. */
static IRAM_ATTR void begin_frame(void)
{
    irq_lock(&video_lock);
    if (changed) {
        shown = next;
        changed = picture_changed = false;
    }
    atomic_fetch_add(&frame, 1);
    irq_unlock(&video_lock);
    memcpy(shown_colors, palette, sizeof shown_colors);
}

static inline __attribute__((always_inline)) void draw_text(uint16_t *out, unsigned place,
                                                            unsigned pixels)
{
    const unsigned line_pixels = shown.text.width;
    const bool lit = (atomic_load(&frame) - shown.placed) / BLINK_FRAMES % 2 == 0;

    for (unsigned done = 0; done < pixels; done += line_pixels)
        text_lines_make(&shown.text, (place + done) / line_pixels, lit, out + done);
}

/* A buffer was sent, and gets the lines from `place` on, a number of pixels. A picture changes here
 * without tearing, and not at VSYNC: its first lines are made at the end of the frame before it. */
static IRAM_ATTR bool fill_buffer(esp_lcd_panel_handle_t from, void *buffer, int place, int size,
                                  void *arg)
{
    uint32_t start = esp_cpu_get_cycle_count();

    (void)from;
    (void)arg;
    if (place == 0)
        begin_frame();
    if (shown.text.rows > 0)
        draw_text(buffer, (unsigned)place, (unsigned)size / sizeof(uint16_t));
    else
        look_up(buffer, shown.picture + place, (unsigned)size / sizeof(uint16_t), shown_colors);

    if (filled == 0)
        first_place = place;
    if (filled < MOST_BUFFERS) {
        starts[filled] = start;
        ends[filled] = esp_cpu_get_cycle_count();
    }
    filled++;

    if (place == 0) { /* only now, so that the first lines don't wait for it */
        Thread *t = atomic_load(&listener);
        if (t)
            thread_wake(t);
    }
    return false; /* thread_wake already asks for the switch */
}

/* With the lock held. Each time is relative to the buffer's own turn, that many periods after the
 * first one. The earliest start is the reference, so that starting late counts as time used. */
static IRAM_ATTR void count_buffers(void)
{
    int32_t reference = 0, slowest = 0;

    for (unsigned i = 1; i < buffers_per_frame; i++) {
        int32_t start = (int32_t)(starts[i] - starts[0]) - (int32_t)i * buffer_cycles;
        if (start < reference)
            reference = start;
    }
    for (unsigned i = 0; i < buffers_per_frame; i++) {
        int32_t used = (int32_t)(ends[i] - starts[0]) - (int32_t)i * buffer_cycles - reference;
        if (used > buffer_cycles)
            counts.late_buffers++;
        if (used > slowest)
            slowest = used;
    }
    unsigned percent = ((unsigned)slowest * 100u + (unsigned)buffer_cycles - 1) /
                       (unsigned)buffer_cycles; /* up, so that 90 is never more than 90 */
    if (percent > counts.slowest_buffer)
        counts.slowest_buffer = percent;
}

/* At VSYNC. */
static IRAM_ATTR bool end_frame(esp_lcd_panel_handle_t from,
                                const esp_lcd_rgb_panel_event_data_t *event, void *arg)
{
    (void)from;
    (void)event;
    (void)arg;
    irq_lock(&video_lock);
    bool whole = filled == buffers_per_frame;
    if (settling > 0) {
        settling--;
    } else if (whole) {
        counts.frames++;
        count_buffers();
    } else {
        counts.lost_frames++;
    }
    if (settling == 0 && whole && usual_place < 0)
        usual_place = first_place;
    if (usual_place < 0 || first_place == usual_place)
        shifted_frames = 0;
    else
        shifted_frames++;
    irq_unlock(&video_lock);
    filled = 0;
    return false;
}

/* ---- The panel ---- */

static bool idf_ok(esp_err_t e, const char *what)
{
    if (e != ESP_OK)
        log_error("graphics", "%s: %s", what, esp_err_to_name(e));
    return e == ESP_OK;
}

static esp_err_t create_panel(void)
{
    esp_lcd_rgb_panel_config_t config = {
        .clk_src = signal_now->clock,
        .timings = signal_now->timing,
        .data_width = 16,
        /* Only means 16 bits per pixel, sent unchanged: ours are 0x0RGB. */
        .in_color_format = LCD_COLOR_FMT_RGB565,
        .bounce_buffer_size_px = signal_now->timing.h_res * BUFFER_LINES,
        .hsync_gpio_num = HSYNC_PIN,
        .vsync_gpio_num = VSYNC_PIN,
        .de_gpio_num = GPIO_NUM_NC,
        .pclk_gpio_num = GPIO_NUM_NC,
        .disp_gpio_num = GPIO_NUM_NC,
        .flags.no_fb = 1,
    };
    const esp_lcd_rgb_panel_event_callbacks_t callbacks = { .on_vsync = end_frame,
                                                            .on_bounce_empty = fill_buffer };
    for (int i = 0; i < ESP_LCD_RGB_BUS_WIDTH_MAX; i++)
        config.data_gpio_nums[i] = i < COLOR_PINS ? color_pins[i] : GPIO_NUM_NC;

    if (signal_now->clock == LCD_CLK_SRC_APLL) {
        esp_err_t e = esp_clk_tree_src_set_freq_hz(SOC_MOD_CLK_APLL, signal_now->apll_hz, NULL);
        if (e != ESP_OK)
            return e;
    }
    esp_err_t e = esp_lcd_new_rgb_panel(&config, &panel);
    if (e != ESP_OK) {
        panel = NULL;
        return e;
    }
    /* The start already fills both buffers, so the callbacks come before. */
    e = esp_lcd_rgb_panel_register_event_callbacks(panel, &callbacks, NULL);
    if (e == ESP_OK)
        e = esp_lcd_panel_reset(panel);
    if (e == ESP_OK)
        e = esp_lcd_panel_init(panel);
    return e;
}

static esp_err_t delete_panel(void)
{
    esp_err_t e = esp_lcd_panel_del(panel);

    panel = NULL;
    return e;
}

typedef struct {
    esp_err_t (*step)(void);
    esp_err_t result;
} Job;

static StaticSemaphore_t job_done;

static void run_job(void *arg)
{
    Job *job = arg;

    job->result = job->step();
    xSemaphoreGive((SemaphoreHandle_t)&job_done);
    vTaskDelete(NULL);
}

/* The panel's interrupts belong to the core that creates it, and are given back there too. */
static esp_err_t run_on_video_core(esp_err_t (*step)(void))
{
    Job job = { .step = step };

    if (xTaskCreatePinnedToCore(run_job, "video", STACK, &job, TASK_PRIORITY, NULL, CORE) != pdPASS)
        return ESP_ERR_NO_MEM;
    xSemaphoreTake((SemaphoreHandle_t)&job_done, portMAX_DELAY);
    return job.result;
}

/* Two frames: the first one is made by the start itself, without an interrupt. */
static bool frames_come(unsigned first)
{
    for (int ms = 0; ms < START_MS; ms++) {
        if (atomic_load(&frame) - first >= 2)
            return true;
        vTaskDelay(1); /* not thread_sleep, which would take a wake-up of the caller's */
    }
    return false;
}

/* ---- The calls ---- */

void video_init(uint16_t *its_palette)
{
    palette = its_palette;
    irq_lock_init(&video_lock);
    xSemaphoreCreateBinaryStatic(&job_done);
}

Error video_start(VideoSignal wanted)
{
    signal_now = &signals[wanted];

    const esp_lcd_rgb_timing_t *t = &signal_now->timing;
    int64_t line = t->h_res + t->hsync_front_porch + t->hsync_pulse_width + t->hsync_back_porch;

    buffers_per_frame = t->v_res / BUFFER_LINES;
    buffer_cycles = (int32_t)(BUFFER_LINES * line * CPU_HZ / t->pclk_hz);
    /* No interrupt comes yet. */
    filled = 0;
    settling = SETTLE_FRAMES;
    usual_place = -1;
    shifted_frames = 0;

    unsigned first = atomic_load(&frame);
    esp_err_t e = run_on_video_core(create_panel);
    if (idf_ok(e, "cannot start the video")) {
        if (frames_come(first)) {
            atomic_store(&running, (int)wanted);
            return OK;
        }
        log_error("graphics", "the video doesn't run");
    }
    video_stop();
    return e == ESP_ERR_NO_MEM ? ERROR_NO_MEMORY : ERROR_NO_ANSWER;
}

static void drive_low(gpio_num_t pin)
{
    ESP_ERROR_CHECK(gpio_set_level(pin, 0));
    ESP_ERROR_CHECK(gpio_output_enable(pin));
}

void video_stop(void)
{
    atomic_store(&running, NOT_RUNNING);
    if (panel)
        ESP_ERROR_CHECK(run_on_video_core(delete_panel));
    for (int i = 0; i < COLOR_PINS; i++)
        drive_low(color_pins[i]);
    drive_low(HSYNC_PIN);
    drive_low(VSYNC_PIN);
}

bool video_runs(VideoSignal *which)
{
    int now = atomic_load(&running);

    if (now == NOT_RUNNING)
        return false;
    *which = (VideoSignal)now;
    return true;
}

void video_set_listener(Thread *t)
{
    atomic_store(&listener, t);
}

unsigned video_frame(void)
{
    return atomic_load(&frame);
}

bool video_change_waits(void)
{
    irq_lock(&video_lock);
    bool waits = picture_changed;
    irq_unlock(&video_lock);
    return waits;
}

void video_new_picture(const uint8_t *picture)
{
    irq_lock(&video_lock);
    next.picture = picture;
    next.text = (TextGrid){ 0 };
    changed = picture_changed = true;
    counts = (VideoCounts){ 0 };
    settling = SETTLE_FRAMES;
    irq_unlock(&video_lock);
}

void video_show(const uint8_t *picture)
{
    irq_lock(&video_lock);
    next.picture = picture;
    changed = picture_changed = true;
    irq_unlock(&video_lock);
}

void video_set_colors(unsigned first, unsigned count, const uint16_t *colors)
{
    irq_lock(&video_lock);
    memcpy(&palette[first], colors, count * sizeof *colors);
    changed = picture_changed = true;
    irq_unlock(&video_lock);
}

void video_show_text(const TextGrid *grid)
{
    irq_lock(&video_lock);
    next.text = grid ? *grid : (TextGrid){ 0 };
    next.placed = atomic_load(&frame) + 1; /* the next one, which takes it */
    changed = true;
    irq_unlock(&video_lock);
}

void video_read_counts(VideoCounts *out)
{
    irq_lock(&video_lock);
    *out = counts;
    irq_unlock(&video_lock);
}

bool video_is_shifted(void)
{
    irq_lock(&video_lock);
    bool shifted = shifted_frames >= SHIFTED_FRAMES;
    irq_unlock(&video_lock);
    return shifted;
}

void video_pretend_shifted(void)
{
    irq_lock(&video_lock);
    usual_place = INT32_MAX;
    irq_unlock(&video_lock);
}
