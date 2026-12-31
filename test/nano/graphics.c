/* The driver graphics, through graphics.h. The signal is read back on its own pins, so no monitor is
 * needed. */
#include "devices/graphics.h"

#include "driver/gpio.h"
#include "esp_cpu.h"
#include "esp_heap_caps.h"
#include "log.h"
#include "nano.h"
#include "soc/gpio_reg.h"
#include "test.h"
#include "video.h"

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
} Expected;

static const Expected wide = { 960, 540, 33.75, 60.05, 562, 960.0 * 540 / (1100 * 562) };
static const Expected normal = { 800, 600, 37.88, 60.32, 628, 800.0 * 600 / (1056 * 628) };

static Device *current;
static atomic_int frames, drawn, wrong_place;

static void added_event(Device *d)
{
    unsigned columns, rows;
    bool kept;

    current = d;
    CHECK(graphics_close_text(d, &kept) == ERROR_GONE);
    CHECK(graphics_open_text(d, &columns, &rows) == ERROR_NOT_SUPPORTED);
}

static void removed_event(Device *d, bool restarting)
{
    (void)restarting;
    CHECK(d == current);
    current = NULL;
}

static void check_place(void)
{
    if (xPortInIsrContext() || xPortGetCoreID() != 0)
        atomic_fetch_add(&wrong_place, 1);
}

static void frame_event(Device *d)
{
    (void)d;
    check_place();
    atomic_fetch_add(&frames, 1);
}

static void drawn_event(Device *d)
{
    (void)d;
    check_place();
    atomic_fetch_add(&drawn, 1);
}

static GraphicsEvents events = {
    .common = { "graphics", added_event, removed_event },
    .frame_event = frame_event,
    .drawn_event = drawn_event,
};

static void wait_frames(int count)
{
    int end = atomic_load(&frames) + count;

    for (int ms = 0; ms < 1000 && atomic_load(&frames) < end; ms++)
        thread_sleep(1);
    CHECK(atomic_load(&frames) >= end);
}

static unsigned read_value(const char *name)
{
    PartValue value;
    ValueData data = { 0 };

    CHECK(part_value_find(&graphics_driver.common.part, name, &value));
    CHECK(part_value_read(&value, &data) == OK);
    return (unsigned)data.unsigned_number;
}

static Framebuffer set_mode(const Expected *mode, unsigned pictures)
{
    Framebuffer f = { 0 };

    CHECK(graphics_set_mode(current, mode->width, mode->height, 256, pictures, &f) == OK);
    CHECK(f.pixels && f.bytes_per_line >= mode->width && (f.second != NULL) == (pictures == 2));
    if (!f.pixels)
        test_end();
    return f;
}

/* ---- The pins ---- */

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
static void check_rates(const Expected *mode)
{
    const uint32_t limit = 100000 * CYCLES_PER_US;
    unsigned lines = 0, begun = 0;
    uint32_t first = 0, last = 0;

    portDISABLE_INTERRUPTS();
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
    portENABLE_INTERRUPTS();

    CHECK(begun == 3);
    double us = (double)(last - first) / CYCLES_PER_US;
    double khz = lines * 1000.0 / us, hz = 2 * 1e6 / us;
    log_info("test", "%ux%u: %u lines in two frames, %d Hz and %d mHz", mode->width, mode->height,
             lines, (int)(khz * 1000), (int)(hz * 1000));
    CHECK(lines + 1 >= 2 * mode->frame_lines && lines <= 2 * mode->frame_lines + 1);
    CHECK(khz > mode->line_khz * 0.99 && khz < mode->line_khz * 1.01);
    CHECK(hz > mode->frame_hz * 0.99 && hz < mode->frame_hz * 1.01);
}

/* With the whole picture in this color, 0x0RGB: its pins are high in the visible part of the frame,
 * the others never, and none during a sync. The syncs are read just before the colors: these may come
 * after the pulse, but still in the time without pixels that follows it. */
static bool shows(const Expected *mode, unsigned color)
{
    const uint32_t two_frames = (uint32_t)(2e6 / mode->frame_hz * CYCLES_PER_US);
    unsigned samples = 0, in_sync = 0, high_in_sync = 0, high[COLOR_PINS] = { 0 };

    uint32_t start = esp_cpu_get_cycle_count();
    while (esp_cpu_get_cycle_count() - start < two_frames) {
        portDISABLE_INTERRUPTS();
        uint64_t before = read_pins(), pins = read_pins();
        portENABLE_INTERRUPTS();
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
        double wanted = color >> i & 1 ? mode->visible : 0;
        good = good && (wanted == 0 ? high[i] == 0 : part > wanted - 0.02 && part < wanted + 0.02);
    }
    if (!good)
        log_info("test", "%ux%u, color %03x: %u samples, %u in a sync, %u times high there; B0 %u, "
                 "G0 %u, R0 %u, R3 %u", mode->width, mode->height, color, samples, in_sync,
                 high_in_sync, high[0], high[4], high[8], high[11]);
    return good;
}

static Color color_of(unsigned bits)
{
    return (Color){ .red = (uint8_t)((bits >> 8 & 15) * 17), .green = (uint8_t)((bits >> 4 & 15) * 17),
                    .blue = (uint8_t)((bits & 15) * 17) };
}

static void set_color(unsigned number, unsigned bits)
{
    Color c = color_of(bits);

    CHECK(graphics_set_palette(current, number, 1, &c) == OK);
}

/* ---- The tests ---- */

static void test_modes(void)
{
    GraphicsMode list[4];
    Framebuffer f;
    unsigned count = 0;
    Color c = { 0 };

    CHECK(graphics_modes(current, list, 1, &count) == OK && count == 2);
    CHECK(graphics_modes(current, list, 4, &count) == OK && count == 2);
    CHECK(list[0].width == 960 && list[0].height == 540);
    CHECK(list[1].width == 800 && list[1].height == 600 && list[1].monitor != MONITOR_REFUSES);
    for (unsigned i = 0; i < 2; i++)
        CHECK(list[i].colors == 256 && list[i].framebuffer && list[i].two_pictures &&
              list[i].changes_palette && !list[i].game_rectangle);

    /* Nothing works before the first mode. */
    CHECK(graphics_show_picture(current, 0) == ERROR_BAD_REQUEST);
    CHECK(graphics_set_palette(current, 0, 1, &c) == ERROR_BAD_REQUEST);
    CHECK(read_value("width") == 0);

    CHECK(graphics_set_mode(current, 848, 480, 256, 1, &f) == ERROR_BAD_REQUEST);
    CHECK(graphics_set_mode(current, 960, 540, 16, 1, &f) == ERROR_BAD_REQUEST);
    CHECK(graphics_set_mode(current, 960, 540, 256, 0, &f) == ERROR_BAD_REQUEST);
    CHECK(graphics_set_mode(current, 960, 540, 256, 3, &f) == ERROR_BAD_REQUEST);
    CHECK(graphics_fill(current, 0, &(Rectangle){ 0, 0, 1, 1 }, 0) == ERROR_NOT_SUPPORTED);
    CHECK(graphics_set_game_rectangle(current, NULL, NULL) == ERROR_NOT_SUPPORTED);
}

static void test_signal(const Expected *mode)
{
    bool kept = false;

    set_mode(mode, 1);
    CHECK(read_value("width") == mode->width && read_value("height") == mode->height);
    CHECK(graphics_close_text(current, &kept) == OK && kept);
    CHECK(graphics_show_picture(current, 1) == ERROR_BAD_REQUEST);
    listen();
    check_rates(mode);
    CHECK(shows(mode, 0)); /* a new palette is black */
    for (int i = 0; i < COLOR_PINS; i++) {
        set_color(0, 1u << i);
        wait_frames(2);
        CHECK(shows(mode, 1u << i));
    }

    int before = atomic_load(&frames);
    uint64_t end_us = time_now_us() + 500000;
    while (time_now_us() < end_us)
        thread_sleep(1);
    int came = atomic_load(&frames) - before;
    CHECK(came >= 29 && came <= 32);
}

static void test_pictures(void)
{
    Framebuffer f = set_mode(&wide, 2);

    listen();
    memset(f.second, 1, wide.width * wide.height);
    /* Two changes in one frame. */
    wait_frames(1);
    set_color(0, 0xf00);
    set_color(1, 0x00f);
    wait_frames(2);
    CHECK(shows(&wide, 0xf00));
    CHECK(graphics_show_picture(current, 1) == OK);
    wait_frames(2);
    CHECK(shows(&wide, 0x00f));
    set_color(1, 0xfff);
    wait_frames(2);
    CHECK(shows(&wide, 0xfff));
    set_color(0, 0);
    CHECK(graphics_show_picture(current, 0) == OK);
    wait_frames(2);
    CHECK(shows(&wide, 0));
    CHECK(graphics_show_picture(current, 2) == ERROR_BAD_REQUEST);

    Color many[2] = { { 0 } };
    CHECK(graphics_set_palette(current, 255, 2, many) == ERROR_BAD_REQUEST);
    CHECK(graphics_set_palette(current, 254, 2, many) == OK);
}

#define FROM_LINE 1000
static uint8_t *from; /* FROM_LINE x 540 */

static uint8_t from_pixel(unsigned x, unsigned y)
{
    return (uint8_t)(x * 5 + y * 3 + 1);
}

static uint8_t old_pixel(unsigned x, unsigned y)
{
    return (uint8_t)(x * 7 + y * 13);
}

static void wait_drawn(int count)
{
    for (int ms = 0; ms < 2000 && atomic_load(&drawn) < count; ms++)
        thread_sleep(1);
}

static void check_copy(const Framebuffer *f, Rectangle to, int transparent)
{
    int before = atomic_load(&drawn), wrong = 0;

    for (unsigned y = 0; y < wide.height; y++)
        for (unsigned x = 0; x < wide.width; x++)
            f->pixels[y * f->bytes_per_line + x] = old_pixel(x, y);
    CHECK(graphics_copy(current, from, FROM_LINE, 0, &to, transparent) == OK);
    wait_drawn(before + 1);
    wait_frames(1);
    CHECK(atomic_load(&drawn) == before + 1);
    for (unsigned y = 0; y < wide.height; y++)
        for (unsigned x = 0; x < wide.width; x++) {
            uint8_t wanted = old_pixel(x, y);
            if (x >= to.x && x < to.x + to.width && y >= to.y && y < to.y + to.height &&
                from_pixel(x - to.x, y - to.y) != transparent)
                wanted = from_pixel(x - to.x, y - to.y);
            wrong += f->pixels[y * f->bytes_per_line + x] != wanted;
        }
    CHECK(wrong == 0);
}

static void test_copy(void)
{
    const Rectangle all = { 0, 0, 960, 540 }, outside = { 1, 0, 960, 540 };
    Framebuffer f = set_mode(&wide, 1);

    check_copy(&f, (Rectangle){ 161, 31, 333, 77 }, NO_TRANSPARENT);
    check_copy(&f, (Rectangle){ 7, 3, 99, 201 }, 5);
    check_copy(&f, (Rectangle){ 959, 0, 1, 540 }, NO_TRANSPARENT);
    check_copy(&f, all, 0);
    check_copy(&f, (Rectangle){ 959, 539, 0, 0 }, NO_TRANSPARENT);

    CHECK(graphics_copy(current, from, FROM_LINE, 0, &outside, NO_TRANSPARENT) == ERROR_BAD_REQUEST);
    CHECK(graphics_copy(current, from, FROM_LINE, 1, &all, NO_TRANSPARENT) == ERROR_BAD_REQUEST);
    CHECK(graphics_copy(current, from, FROM_LINE, 0, &all, 256) == ERROR_BAD_REQUEST);
    CHECK(graphics_copy(current, from, FROM_LINE, 0, &all, -2) == ERROR_BAD_REQUEST);

    /* One at a time; and a mode ends it, also for its event. */
    int before = atomic_load(&drawn);
    CHECK(graphics_copy(current, from, FROM_LINE, 0, &all, NO_TRANSPARENT) == OK);
    CHECK(graphics_copy(current, from, FROM_LINE, 0, &all, NO_TRANSPARENT) == ERROR_BAD_REQUEST);
    set_mode(&normal, 1);
    wait_frames(2);
    CHECK(atomic_load(&drawn) == before + 1);
}

static size_t free_internal(void)
{
    return heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
}

static void test_many_modes(void)
{
    MemInfo before, after;

    set_mode(&wide, 1);
    wait_frames(4); /* the short task's memory is freed a little later */
    mem_info(&before);
    size_t internal = free_internal();
    for (unsigned i = 0; i < 20; i++)
        set_mode(i / 2 % 2 ? &wide : &normal, 1 + i % 2);
    set_mode(&wide, 1);
    wait_frames(4);
    mem_info(&after);
    log_info("test", "internal memory: %u bytes free, then %u", (unsigned)internal,
             (unsigned)free_internal());
    CHECK(after.free == before.free && free_internal() == internal);
}

static void test_repair(void)
{
    unsigned before = read_value("video_restarts");

    CHECK(before == 0);
    video_pretend_shifted();
    for (int ms = 0; ms < 500 && read_value("video_restarts") == before; ms++)
        thread_sleep(1);
    CHECK(read_value("video_restarts") == before + 1);
    wait_frames(3);
    listen();
    check_rates(&wide);
}

static void test_nonstop(void)
{
    const Rectangle all = { 0, 0, 960, 540 };
    int copies = 0, refused = 0;

    set_mode(&wide, 1);
    uint64_t end_us = time_now_us() + 5000000;
    while (time_now_us() < end_us) {
        int before = atomic_load(&drawn);
        refused += graphics_copy(current, from, FROM_LINE, 0, &all, NO_TRANSPARENT) != OK;
        wait_drawn(before + 1);
        copies++;
    }
    wait_frames(1);
    log_info("test", "%d copies of the screen in 5 s; %u frames, %u lost, %u late buffers, the slowest "
             "took %u%%", copies, read_value("frames"), read_value("lost_frames"),
             read_value("late_buffers"), read_value("slowest_buffer"));
    CHECK(refused == 0 && read_value("frames") > 290 && read_value("lost_frames") == 0);
    CHECK(read_value("video_restarts") == 1); /* the one of test_repair */
}

static Error run_test_picture(const char *width)
{
    char answer[64];
    Part *part = &graphics_driver.common.part;

    return part_action_run(part, part_action_find(part, "test_picture"), &width, 1, answer,
                           sizeof answer);
}

static void test_restart(void)
{
    const Rectangle all = { 0, 0, 960, 540 };

    CHECK(graphics_copy(current, from, FROM_LINE, 0, &all, NO_TRANSPARENT) == OK);
    CHECK(driver_restart(&graphics_driver.common) == OK && current);
    CHECK(read_value("width") == 0 && read_value("video_restarts") == 0);
    CHECK(run_test_picture("850") == ERROR_BAD_REQUEST);
    CHECK(run_test_picture("960") == OK && read_value("width") == 960);
    CHECK(run_test_picture("800") == OK && read_value("width") == 800);
    wait_frames(2);
    listen();
    check_rates(&normal);
}

static void test_stop(void)
{
    uint64_t high = 0;

    drivers_stop();
    listen();
    int before = atomic_load(&frames);
    for (int ms = 0; ms < 50; ms++) {
        high |= read_pins();
        thread_sleep(1);
    }
    high &= HSYNC | VSYNC | BIT64(48) | BIT64(47) | BIT64(33) | BIT64(32) | BIT64(2) | BIT64(27) |
            BIT64(26) | BIT64(23) | BIT64(3) | BIT64(22) | BIT64(21) | BIT64(20);
    CHECK(high == 0 && atomic_load(&frames) == before);
}

static Driver *const list[] = { &i2c_bus_driver.common, &graphics_driver.common, NULL };

void kernel_main(void)
{
    from = mem_alloc(FROM_LINE * 540);
    CHECK(from != NULL);
    events_register(&events.common);
    drivers_start(list);
    CHECK(current != NULL);
    if (!from || !current)
        test_end();
    for (unsigned y = 0; y < 540; y++)
        for (unsigned x = 0; x < FROM_LINE; x++)
            from[y * FROM_LINE + x] = from_pixel(x, y);

    test_modes();
    test_signal(&wide);
    test_signal(&normal);
    test_pictures();
    test_copy();
    test_many_modes();
    test_repair();
    test_nonstop();
    test_restart();
    CHECK(atomic_load(&wrong_place) == 0);
    test_stop();
    test_end();
}
