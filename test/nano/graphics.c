/* The driver graphics, through graphics.h. The signal is read back on its own pins, so no monitor is
 * needed. With the argument "text-960" or "text-800", the text mode in that size: together they are
 * too long for one test. Its lines, pixel by pixel, are in text-lines.c. */
#include "devices/graphics.h"

#include "build/tests.h"
#include "esp_heap_caps.h"
#include "log.h"
#include "nano.h"
#include "signal-pins.h"
#include "test.h"
#include "video.h"

static Device *current;
static atomic_int frames, drawn, wrong_place;

static void added_event(Device *d)
{
    unsigned columns, rows;
    bool kept;
    GraphicsMode mode;
    Framebuffer f;
    unsigned pictures;

    current = d;
    CHECK(graphics_current_mode(d, &mode, &pictures, &f) == ERROR_GONE);
    CHECK(graphics_close_text(d, &kept) == ERROR_GONE);
    CHECK(graphics_open_text(d, &columns, &rows) == ERROR_GONE);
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

static bool text_shows(void)
{
    PartValue value;
    ValueData data = { 0 };

    CHECK(part_value_find(&graphics_driver.common.part, "text", &value));
    CHECK(part_value_read(&value, &data) == OK);
    return data.boolean;
}

static Framebuffer set_mode(const Expected *mode, unsigned pictures)
{
    Framebuffer f = { 0 };

    CHECK(graphics_set_mode(current, mode->width, mode->height, 256, pictures, &f) == OK);
    CHECK(f.pixels && f.bytes_per_line >= mode->width && (f.second != NULL) == (pictures == 2));
    if (!f.pixels)
        test_end();

    GraphicsMode now_mode = { 0 };
    Framebuffer now = { 0 };
    unsigned now_pictures = 0;
    CHECK(graphics_current_mode(current, &now_mode, &now_pictures, &now) == OK);
    CHECK(now_mode.width == mode->width && now_mode.height == mode->height &&
          now_mode.monitor == MONITOR_UNKNOWN && now_pictures == pictures);
    CHECK(now.pixels == f.pixels && now.second == f.second && now.bytes_per_line == f.bytes_per_line);
    return f;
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

/* All of a picture in one color. With rests, as the driver's copies: at full speed the video doesn't
 * get enough of the PSRAM, and the picture may shift. */
static void paint(uint8_t *picture, uint8_t color, size_t size)
{
    for (size_t done = 0; done < size; done += 8192) {
        memset(picture + done, color, size - done < 8192 ? size - done : 8192);
        thread_sleep(1);
    }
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

/* color_before: the one that number 0 has from before, in bits. */
static void test_signal(const Expected *mode, unsigned color_before)
{
    bool kept = false;

    set_mode(mode, 1);
    CHECK(read_value("width") == mode->width && read_value("height") == mode->height);
    CHECK(graphics_close_text(current, &kept) == OK && kept);
    CHECK(graphics_show_picture(current, 1) == ERROR_BAD_REQUEST);
    listen();
    check_rates(mode);
    CHECK(shows(mode, color_before)); /* it keeps its colors */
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
    paint(f.second, 1, wide.width * wide.height);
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

static uint16_t *palette_now(void)
{
    void *memory = NULL;
    size_t size = 0;

    CHECK(graphics_palette(current, &memory, &size) == OK && size == 512);
    if (!memory)
        test_end();
    return memory;
}

static bool is_black(const uint8_t *picture, const Expected *mode)
{
    for (size_t i = 0; i < (size_t)mode->width * mode->height; i++)
        if (picture[i] != 0)
            return false;
    return true;
}

/* Programs have these addresses in their hands, so nothing may move them. */
static void test_memory_stays(void)
{
    const Expected *const modes[] = { &normal, &wide, &wide };
    const Framebuffer first = set_mode(&wide, 2);
    uint16_t *palette = palette_now();
    unsigned previous = 2;

    CHECK((uintptr_t)first.pixels % 128 == 0 && (uintptr_t)first.second % 128 == 0);
    set_color(7, 0x3c5);
    CHECK(palette[7] == 0x3c5);
    for (unsigned i = 0; i < 3; i++)
        for (unsigned pictures = 2; pictures >= 1; pictures--) {
            paint(first.pixels, 7, wide.width * wide.height);
            paint(first.second, 7, wide.width * wide.height);
            CHECK(graphics_show_picture(current, 1) == (previous == 2 ? OK : ERROR_BAD_REQUEST));
            Framebuffer f = set_mode(modes[i], pictures);
            previous = pictures;
            CHECK(f.pixels == first.pixels && (pictures == 1 || f.second == first.second));
            CHECK(is_black(f.pixels, modes[i]) && (pictures == 1 || is_black(f.second, modes[i])));
            CHECK(palette_now() == palette && palette[7] == 0x3c5);
        }

    /* A color that is written there shows from the next frame on. */
    Framebuffer f = set_mode(&wide, 1);
    paint(f.pixels, 7, wide.width * wide.height);
    listen();
    wait_frames(2);
    CHECK(shows(&wide, 0x3c5));
    palette[7] = 0xa3c;
    wait_frames(2);
    CHECK(shows(&wide, 0xa3c));
    set_color(8, 0xfff);
    CHECK(palette[7] == 0xa3c && palette[8] == 0xfff);
    CHECK(read_value("video_restarts") == 0); /* clearing the pictures didn't shift them */

    CHECK(driver_restart(&graphics_driver.common) == OK && current);
    CHECK(palette_now() == palette && palette[7] == 0xa3c);
    f = set_mode(&wide, 2);
    CHECK(f.pixels == first.pixels && f.second == first.second);
    set_color(0, 0);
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

static void log_video(const Expected *mode, const char *what)
{
    log_info("test", "%ux%u, %s: %u frames, %u lost, %u late buffers, the slowest took %u%%",
             mode->width, mode->height, what, read_value("frames"), read_value("lost_frames"),
             read_value("late_buffers"), read_value("slowest_buffer"));
}

/* Nothing else runs. From the other mode, or the counts have the clearing of the picture too. */
static void test_quiet(const Expected *mode)
{
    set_mode(mode == &wide ? &normal : &wide, 1);
    set_mode(mode, 1);
    wait_frames(2);
    thread_sleep(1000);
    wait_frames(2);
    log_video(mode, "nothing else");
    CHECK(read_value("lost_frames") == 0 && read_value("late_buffers") == 0);
    CHECK(read_value("slowest_buffer") <= 90);
}

/* At 960x540, where the video leaves less of the PSRAM. */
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
    log_info("test", "%d copies of the screen in 5 s", copies);
    log_video(&wide, "copies");
    CHECK(refused == 0 && read_value("frames") > 290 && read_value("lost_frames") == 0);
    CHECK(read_value("video_restarts") == 1); /* the one of test_repair */
}

/* ---- The text mode ---- */

static void open_text(const Expected *mode)
{
    unsigned columns = 0, rows = 0;

    CHECK(graphics_open_text(current, &columns, &rows) == OK);
    CHECK(columns == mode->columns && rows == mode->rows && text_shows());
}

/* All the cells the same. */
static void fill_text(const Expected *mode, TextCell cell)
{
    TextCell row[135];

    for (unsigned i = 0; i < mode->columns; i++)
        row[i] = cell;
    for (unsigned y = 0; y < mode->rows; y++)
        CHECK(graphics_write_text(current, 0, y, row, mode->columns) == OK);
}

static void check_no_text(void)
{
    const TextCell cell = { 'x', 1, 2 };

    CHECK(!text_shows());
    CHECK(graphics_write_text(current, 0, 0, &cell, 1) == ERROR_BAD_REQUEST);
    CHECK(graphics_scroll_text(current, 1) == ERROR_BAD_REQUEST);
    CHECK(graphics_place_cursor(current, 0, 0, false) == ERROR_BAD_REQUEST);
}

/* The list of threads, which kshell reads each time that it opens, neither holds up the video's
 * interrupt nor loses its wake-ups of the driver's thread. */
static void test_threads_list(void)
{
    static ThreadInfo threads[64];
    unsigned empty = 0;

    set_mode(&wide, 1);
    int before = atomic_load(&frames);
    uint64_t end_us = time_now_us() + 2000000;
    while (time_now_us() < end_us) {
        empty += threads_list(threads, 64) == 0;
        thread_sleep(1);
    }
    CHECK(empty == 0);
    CHECK(atomic_load(&frames) - before >= 118);
    wait_frames(2);
    CHECK(read_value("lost_frames") == 0 && read_value("video_restarts") == 0);
}

static void test_repair(void)
{
    unsigned before = read_value("video_restarts");

    CHECK(before == 0);
    open_text(&wide); /* which stays */
    fill_text(&wide, (TextCell){ ' ', 0, 15 });
    video_pretend_shifted();
    for (int ms = 0; ms < 500 && read_value("video_restarts") == before; ms++)
        thread_sleep(1);
    CHECK(read_value("video_restarts") == before + 1);
    wait_frames(3);
    listen();
    check_rates(&wide);
    CHECK(text_shows());
    CHECK(shows_part(&wide, 0xfff, wide.visible * (135 * 7 * 36 * 14) / (960 * 540)));
}

static void test_text(const Expected *mode)
{
    static const uint16_t colors[16] = { 0x000, 0xa00, 0x0a0, 0xa50, 0x00a, 0xa0a, 0x0aa, 0xaaa,
                                         0x555, 0xf55, 0x5f5, 0xff5, 0x55f, 0xf5f, 0x5ff, 0xfff };
    const double part = mode->visible * (mode->columns * 7 * mode->rows * 14) /
                        (mode->width * mode->height);
    const size_t size = (size_t)mode->width * mode->height;
    Framebuffer f = set_mode(mode, 2);
    bool kept = false;

    for (size_t i = 0; i < size; i++)
        f.pixels[i] = (uint8_t)(i * 7 % 251);
    paint(f.second, 9, size);
    check_no_text();
    listen();

    open_text(mode);
    wait_frames(2);
    CHECK(shows(mode, 0)); /* empty, and no cursor */
    for (unsigned i = 0; i < 16; i++) {
        fill_text(mode, (TextCell){ ' ', 0, (uint8_t)i });
        wait_frames(2);
        CHECK(shows_part(mode, colors[i], part));
    }

    /* One bad cell, after more than the driver writes at once: nothing is written. */
    TextCell bad[40];
    for (unsigned i = 0; i < 40; i++)
        bad[i] = (TextCell){ ' ', 0, 15 };
    bad[39].paper = 16;
    fill_text(mode, (TextCell){ ' ', 0, 0 });
    CHECK(graphics_write_text(current, 0, 0, bad, 40) == ERROR_BAD_REQUEST);
    CHECK(graphics_write_text(current, mode->columns - 39, 0, bad, 40) == ERROR_BAD_REQUEST);
    wait_frames(2);
    CHECK(shows(mode, 0));

    /* Scrolled away, and opened again: empty. */
    fill_text(mode, (TextCell){ ' ', 0, 15 });
    CHECK(graphics_scroll_text(current, mode->rows) == OK);
    wait_frames(2);
    CHECK(shows(mode, 0));
    fill_text(mode, (TextCell){ ' ', 0, 15 });
    open_text(mode);
    wait_frames(2);
    CHECK(shows(mode, 0));

    /* What changes in the picture meanwhile shows once it is back. */
    set_color(9, 0x3c5);
    CHECK(graphics_show_picture(current, 1) == OK);
    wait_frames(2);
    CHECK(shows(mode, 0));
    CHECK(graphics_close_text(current, &kept) == OK && kept);
    wait_frames(2);
    CHECK(shows(mode, 0x3c5));
    check_no_text();

    unsigned wrong = 0;
    for (size_t i = 0; i < size; i++)
        wrong += f.pixels[i] != (uint8_t)(i * 7 % 251) || f.second[i] != 9;
    CHECK(wrong == 0);
}

/* A mode ends the text mode, also when the two grids have different widths. */
static void test_text_modes(void)
{
    MemInfo before, after;

    set_mode(&wide, 1);
    wait_frames(4);
    mem_info(&before);
    size_t internal = free_internal();
    for (unsigned i = 0; i < 20; i++) {
        const Expected *mode = i % 2 ? &wide : &normal;

        open_text(i % 2 ? &normal : &wide);
        set_mode(mode, 1);
        check_no_text();
        set_color(0, 0xf0f);
        wait_frames(2);
        CHECK(shows(mode, 0xf0f));
        if (i % 4 == 3) { /* the same size again */
            open_text(mode);
            set_mode(mode, 1);
            check_no_text();
        }
    }
    wait_frames(4);
    mem_info(&after);
    CHECK(after.free == before.free && free_internal() == internal);
}

/* Also with the list of threads, which kshell reads each time that it opens: it must neither hold up
 * the video's interrupt nor lose its wake-ups of the driver's thread. */
static void test_text_nonstop(const Expected *mode)
{
    static ThreadInfo threads[64];
    TextCell row[135];
    unsigned rows = 0, refused = 0, restarts = read_value("video_restarts");

    set_mode(mode, 1);
    open_text(mode);
    wait_frames(3);
    int before = atomic_load(&frames);
    uint64_t end_us = time_now_us() + 10000000;
    while (time_now_us() < end_us) {
        for (unsigned i = 0; i < mode->columns; i++)
            row[i] = (TextCell){ (uint16_t)(' ' + (rows + i) % 95), (uint8_t)((rows + i) % 16),
                                 (uint8_t)(rows % 16) };
        refused += graphics_write_text(current, 0, mode->rows - 1, row, mode->columns) != OK;
        refused += graphics_place_cursor(current, rows % mode->columns, mode->rows - 1, true) != OK;
        refused += graphics_scroll_text(current, 1) != OK;
        if (rows++ % 16 == 0)
            refused += threads_list(threads, 64) == 0;
    }
    int came = atomic_load(&frames) - before;
    log_info("test", "%ux%u: %u rows of text in 10 s, %d frame events; %u frames, %u lost, %u late "
             "buffers, the slowest took %u%%", mode->width, mode->height, rows, came,
             read_value("frames"), read_value("lost_frames"), read_value("late_buffers"),
             read_value("slowest_buffer"));
    CHECK(refused == 0 && came >= 595 && came <= 608);
    CHECK(read_value("lost_frames") == 0 && read_value("late_buffers") == 0);
    CHECK(read_value("slowest_buffer") <= 90 && read_value("video_restarts") == restarts);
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
    open_text(&wide);
    CHECK(run_test_picture("800") == OK && read_value("width") == 800);
    check_no_text();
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

    if (strcmp(test_argument, "text-960") == 0) {
        test_text(&wide);
        test_text_nonstop(&wide);
    } else if (strcmp(test_argument, "text-800") == 0) {
        test_text(&normal);
        test_text_modes();
        test_text_nonstop(&normal);
    } else {
        test_modes();
        test_signal(&wide, 0);
        test_signal(&normal, 1u << (COLOR_PINS - 1));
        test_memory_stays();
        test_pictures();
        test_copy();
        test_many_modes();
        test_threads_list();
        test_repair();
        test_quiet(&wide);
        test_quiet(&normal);
        test_nonstop();
        test_restart();
    }
    CHECK(atomic_load(&wrong_place) == 0);
    test_stop();
    test_end();
}
