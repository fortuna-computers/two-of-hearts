#include "checks.h"

#include <stdio.h>
#include <string.h>

#include "driver/dedic_gpio.h"
#include "esp_attr.h"
#include "esp_cpu.h"
#include "esp_rom_sys.h"
#include "hal/dedic_gpio_cpu_ll.h"

#include "crash-video.h"
#include "wiring.h"

#define CYCLES_PER_US 400
#define FRAME_LIMIT (40000 * CYCLES_PER_US)
#define COLOR_FRAMES 1
#define PLACE_FRAMES 5
#define MEAN_TOLERANCE 50 // hundredths of a pixel
// One pixel lasts 27 ns, and some of its pulses fall between two readings of the pin. The place is
// where the pulse begins, so a wider column shows a shift as well.
#define COLUMN_WIDTH 4
#define WHITE 0x3F
#define BLACK 0

// The pins read by an instruction of the CPU, in a few ns; the usual registers take about 300.
enum { HSYNC = 1, VSYNC = 2, COLOR = 4 }; // the color is R3
static uint32_t fast_offset;

bool checks_init(void)
{
    const int pins[] = {HSYNC_GPIO, VSYNC_GPIO, lines[0].gpio};
    const dedic_gpio_bundle_config_t config = {
        .gpio_array = pins,
        .array_size = sizeof(pins) / sizeof(pins[0]),
        .flags.in_en = 1,
    };
    dedic_gpio_bundle_handle_t bundle;
    if (dedic_gpio_new_bundle(&config, &bundle) != ESP_OK ||
        dedic_gpio_get_in_offset(bundle, &fast_offset) != ESP_OK) {
        printf("FAILED: the fast reading of the pins\n");
        return false;
    }
    return true;
}

static inline __attribute__((always_inline)) uint32_t read_fast(uint32_t offset)
{
    return dedic_gpio_cpu_ll_read_in() >> offset;
}

void wait_us(uint32_t us)
{
    // In parts: the counter of cycles turns over after 10 s.
    for (; us > 1000; us -= 1000)
        esp_rom_delay_us(1000);
    esp_rom_delay_us(us);
}

IRAM_ATTR bool wait_vsync(void)
{
    uint32_t since = esp_cpu_get_cycle_count();
    for (uint32_t level = VSYNC;; level = 0) { // it ends, then the next one begins
        while ((read_fast(fast_offset) & VSYNC) == level) {
            if (esp_cpu_get_cycle_count() - since > FRAME_LIMIT)
                return false;
        }
        if (level == 0)
            return true;
    }
}

static uint32_t line_total(const signal_t *signal)
{
    return signal_line_total(signal);
}

static uint32_t cycles_of(const signal_t *signal, uint32_t pixels)
{
    return (uint64_t)pixels * CYCLES_PER_US * 1000000 / signal->timing.pclk_hz;
}

static int hundredths_of_pixel(const signal_t *signal, uint32_t cycles)
{
    return (uint64_t)cycles * signal->timing.pclk_hz * 100 / (CYCLES_PER_US * 1000000ULL);
}

static int tenths_of_pixel(const signal_t *signal, uint32_t cycles)
{
    return (uint64_t)cycles * signal->timing.pclk_hz * 10 / (CYCLES_PER_US * 1000000ULL);
}

/* ---- The colors ---- */

static void fill(const signal_t *signal, uint8_t *picture, uint8_t color)
{
    size_t size = signal->timing.h_res * signal->timing.v_res;
    memset(picture, color, size);
    crash_video_write_back(picture, size);
}

// The sync lines are read just before the colors: these may come after the pulse, but still in the
// back porch, where they must be low too.
static bool check_color(const signal_t *signal, int color)
{
    const uint32_t frame = cycles_of(signal, line_total(signal) * signal_frame_total(signal));
    const uint32_t want = 1000ULL * signal->timing.h_res * signal->timing.v_res /
                          (line_total(signal) * signal_frame_total(signal));
    const uint64_t syncs = 1ULL << HSYNC_GPIO | 1ULL << VSYNC_GPIO;
    uint32_t samples = 0, in_sync = 0, high_in_sync = 0, high[COLOR_LINES] = {0};

    uint32_t start = esp_cpu_get_cycle_count();
    while (esp_cpu_get_cycle_count() - start < COLOR_FRAMES * frame) {
        bool sync = read_pins() & syncs;
        uint64_t pins = read_pins();
        samples++;
        in_sync += sync;
        for (int i = 0; i < COLOR_LINES; i++) {
            bool level = pins >> lines[i].gpio & 1;
            high[i] += level;
            high_in_sync += level && sync;
        }
    }

    bool ok = in_sync > 0 && high_in_sync == 0;
    for (int i = 0; i < COLOR_LINES; i++) {
        // lines[] goes from R3 to B0, as the bits of the color do.
        bool lit = text_colors[color] >> (COLOR_LINES - 1 - i) & 1;
        int share = 1000ULL * high[i] / samples;
        bool right = lit ? share >= (int)want - 20 && share <= (int)want + 20 : high[i] == 0;
        if (!right)
            esp_rom_printf("FAILED: color %d (%03x): %s high in %d of 1000 samples, not %d\n",
                           color, text_colors[color], lines[i].name, share, lit ? want : 0);
        ok = ok && right;
    }
    if (in_sync == 0 || high_in_sync > 0)
        esp_rom_printf("FAILED: color %d: %d samples in a sync, %d times a color high there\n",
                       color, in_sync, high_in_sync);
    return ok;
}

bool check_colors(const signal_t *signal, uint8_t *picture)
{
    bool ok = true;
    for (int i = 0; i < TEXT_COLORS; i++) {
        fill(signal, picture, crash_video_color(text_colors[i]));
        // The frame that is being sent has some of both.
        ok = wait_vsync() && wait_vsync() && check_color(signal, i) && ok;
    }
    esp_rom_printf("  colors: %s\n", ok ? "each of the 16 on its own pins, none in a sync"
                                        : "FAILED");
    return ok;
}

/* ---- The place of the picture ---- */

// One frame, from one VSYNC to the next, in cycles.
typedef struct {
    uint32_t length;
    uint32_t hsyncs;
    uint32_t pulses;          // of the color
    uint32_t first, last;     // from VSYNC to the start of the first pulse and the end of the last
    uint32_t nearest, farthest; // from an HSYNC to the start of a pulse
    uint32_t sum;               // of the same, for all the pulses
} frame_t;

// A line takes a whole number of the CPU's cycles, so without this every line would be read at the
// same points, with the same error, and the mean would keep it.
static inline __attribute__((always_inline)) void change_phase(uint32_t time, uint32_t *random)
{
    *random = *random * 1664525 + 1013904223;
    const uint32_t wait = 20 + (*random >> 26); // up to 8 pixels, less than any porch
    while (esp_cpu_get_cycle_count() - time < wait)
        ;
}

IRAM_ATTR __attribute__((noinline)) static bool watch_frame(frame_t *frame)
{
    const uint32_t offset = fast_offset;
    uint32_t random = esp_cpu_get_cycle_count();
    frame_t f = {.nearest = UINT32_MAX};
    if (!wait_vsync())
        return false;
    const uint32_t start = esp_cpu_get_cycle_count();
    uint32_t before = read_fast(offset), hsync = start;
    for (;;) {
        uint32_t now = read_fast(offset);
        uint32_t time = esp_cpu_get_cycle_count();
        uint32_t changed = now ^ before;
        if (changed == 0) {
            if (time - start > FRAME_LIMIT)
                return false;
            continue;
        }
        before = now;
        if (changed & now & HSYNC) {
            hsync = time;
            f.hsyncs++;
            change_phase(time, &random);
        }
        if (changed & COLOR) {
            if (now & COLOR) {
                uint32_t after = time - hsync;
                if (f.pulses++ == 0)
                    f.first = time - start;
                f.nearest = after < f.nearest ? after : f.nearest;
                f.farthest = after > f.farthest ? after : f.farthest;
                f.sum += after;
            } else {
                f.last = time - start;
                change_phase(time, &random);
            }
        }
        if (changed & now & VSYNC) {
            f.length = time - start;
            *frame = f;
            return true;
        }
    }
}

static bool near(uint32_t value, uint32_t want, uint32_t tolerance)
{
    return value + tolerance >= want && value <= want + tolerance;
}

static bool check_rates(const signal_t *signal, const frame_t *frame)
{
    uint32_t want = cycles_of(signal, line_total(signal) * signal_frame_total(signal));
    uint32_t count = signal_frame_total(signal);
    // The first HSYNC begins with VSYNC, so it may be seen just before or just after.
    if (near(frame->length, want, want / 100) && near(frame->hsyncs, count, 1))
        return true;
    esp_rom_printf("FAILED: a frame of %d us with %d HSYNC, not %d with %d\n",
                   frame->length / CYCLES_PER_US, frame->hsyncs, want / CYCLES_PER_US, count);
    return false;
}

// The pulses of the color must begin at the picture's first pixel. The pins are read about every
// 1.2 pixels, so one distance between two edges may be wrong by that much, and by more after VSYNC,
// where the watching begins. So these only tell the line, and the mean of a frame's many pulses
// tells the pixel.
static bool check_pulses(const signal_t *signal, const char *what, const char *when,
                         uint32_t pulses, uint32_t end)
{
    const esp_lcd_rgb_timing_t *t = &signal->timing;
    const uint32_t left = t->hsync_pulse_width + t->hsync_back_porch;
    const uint32_t top = (t->vsync_pulse_width + t->vsync_back_porch) * line_total(signal);
    const uint32_t tolerance = cycles_of(signal, 2);
    const uint32_t frame_tolerance = cycles_of(signal, 3);

    frame_t frame;
    int mean = 0;
    bool ok = true;
    for (int i = 0; ok && i < PLACE_FRAMES; i++) {
        if (!watch_frame(&frame)) {
            esp_rom_printf("FAILED: no VSYNC\n");
            return false;
        }
        mean = frame.pulses ? hundredths_of_pixel(signal, frame.sum / frame.pulses) : 0;
        ok = check_rates(signal, &frame) && frame.pulses == pulses &&
             (pulses == 1 || near(mean, left * 100, MEAN_TOLERANCE)) &&
             near(frame.nearest, cycles_of(signal, left), tolerance) &&
             near(frame.farthest, cycles_of(signal, left), tolerance) &&
             near(frame.first, cycles_of(signal, top + left), frame_tolerance) &&
             near(frame.last, cycles_of(signal, top + left + end), frame_tolerance);
    }
    int nearest = tenths_of_pixel(signal, frame.nearest);
    int farthest = tenths_of_pixel(signal, frame.farthest);
    int first = tenths_of_pixel(signal, frame.first);
    int last = tenths_of_pixel(signal, frame.last);
    esp_rom_printf("  %s%s, %s: %d pulses (%d), %d.%d to %d.%d pixels after HSYNC (%d), mean %d.%02d, from "
                   "%d.%d (%d) to %d.%d (%d) after VSYNC\n",
                   ok ? "" : "FAILED: ", when, what, frame.pulses, pulses, nearest / 10,
                   nearest % 10, farthest / 10, farthest % 10, left, mean / 100, mean % 100, first / 10, first % 10,
                   top + left, last / 10, last % 10, top + left + end);
    return ok;
}

static void draw_column(const signal_t *signal, uint8_t *picture, int x)
{
    const int width = signal->timing.h_res, height = signal->timing.v_res;
    fill(signal, picture, BLACK);
    for (int y = 0; y < height; y++)
        memset(picture + y * width + x, WHITE, COLUMN_WIDTH);
    crash_video_write_back(picture, width * height);
}

static bool check_column(const signal_t *signal, const char *when)
{
    return wait_vsync() && wait_vsync() &&
           check_pulses(signal, "first column", when, signal->timing.v_res,
                        (signal->timing.v_res - 1) * line_total(signal) + COLUMN_WIDTH);
}

bool check_place(const signal_t *signal, uint8_t *picture, const char *when)
{
    const int width = signal->timing.h_res;

    fill(signal, picture, BLACK);
    memset(picture, WHITE, width);
    crash_video_write_back(picture, width);
    bool ok = wait_vsync() && wait_vsync() && check_pulses(signal, "first line", when, 1, width);

    draw_column(signal, picture, 0);
    return check_column(signal, when) && ok;
}

bool check_sees_shift(const signal_t *signal, uint8_t *picture)
{
    draw_column(signal, picture, 1);
    bool seen = !check_column(signal, "one pixel to the right, must fail");
    if (!seen)
        esp_rom_printf("FAILED: a shift of one pixel isn't seen\n");
    return seen;
}
