/* The module screen on the emulator's screen, pixel by pixel: the text, the picture, two of them that swap, and what
 * kshell finds and leaves. */
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>

#include "block.h"
#include "database.h"
#include "driver.h"
#include "kernel.h"
#include "kshell.h"
#include "log.h"
#include "pc.h"
#include "process.h"
#include "process/process_internal.h"
#include "ramdisk.h"
#include "resolver.h"
#include "screen/screen.h"
#include "test.h"
#include "utilities/font.h"

enum { COLUMNS = 135, ROWS = 36, WIDTH = 960, HEIGHT = 540 };

static Database *settings;
static TextCell *cells;
static Block *text;
static int to_kshell, real_output;

static void set_text_mode(bool on)
{
    CHECK(db_set_bool(settings, "text_mode", on) == OK && db_flush(settings) == OK);
}

/* ---- What the monitor shows ---- */

static bool is_color(const uint8_t *rgb, uint8_t red, uint8_t green, uint8_t blue)
{
    return rgb[0] == red && rgb[1] == green && rgb[2] == blue;
}

/* Are all the cells those of the text, in yellow on dark blue where they aren't empty, and the rest black? */
static bool text_shows(void)
{
    Snapshot s;
    int wrong = 0;

    if (!screen_snapshot(&s))
        return false;
    if (s.width != WIDTH || s.height != HEIGHT) {
        free(s.rgb);
        return false;
    }
    const unsigned left = (WIDTH - COLUMNS * FONT_WIDTH) / 2, top = (HEIGHT - ROWS * FONT_HEIGHT) / 2;
    for (unsigned y = 0; y < HEIGHT; y++)
        for (unsigned x = 0; x < WIDTH; x++) {
            const uint8_t *rgb = s.rgb + (y * WIDTH + x) * 3;
            const unsigned column = (x - left) / FONT_WIDTH, row = (y - top) / FONT_HEIGHT;
            const bool inside = x >= left && y >= top && column < COLUMNS && row < ROWS;
            const TextCell c = inside ? cells[row * COLUMNS + column] : (TextCell){ ' ', 7, 0 };
            const bool ink = font_shape(c.character)[(y - top) % FONT_HEIGHT] >> (7 - (x - left) % FONT_WIDTH) & 1;

            if (c.paper == 0)
                wrong += !is_color(rgb, 0, 0, 0);
            else
                wrong += ink ? !is_color(rgb, 0xff, 0xff, 0x55) : !is_color(rgb, 0, 0, 0xaa);
        }
    free(s.rgb);
    return wrong == 0;
}

/* The picture, which nobody drew on. */
static bool black_shows(void)
{
    Snapshot s;
    bool black = true;

    if (!screen_snapshot(&s))
        return false;
    for (size_t i = 0; i < (size_t)s.width * s.height * 3 && black; i++)
        black = s.rgb[i] == 0;
    black = black && s.width == WIDTH && s.height == HEIGHT;
    free(s.rgb);
    return black;
}

/* ---- The picture ---- */

static uint8_t *pixels;
static const uint16_t *palette;
static Block *pixels_block;
static int64_t width, height;

static void open_picture(void)
{
    void *memory = NULL;

    CHECK(db_get_int(settings, "width", &width) == OK && db_get_int(settings, "height", &height) == OK);
    CHECK(block_open("/dev/screen/pixels0", OPEN_WRITE, &pixels_block) == OK);
    CHECK(block_map(pixels_block, &memory) == OK);
    pixels = memory;
}

/* All the colors of the palette, in squares. */
static void draw(void)
{
    for (int64_t y = 0; y < height; y++)
        for (int64_t x = 0; x < width; x++)
            pixels[y * width + x] = (uint8_t)(x / 16 % 16 + y / 16 % 16 * 16);
}

static bool picture_shows(void)
{
    Snapshot s;
    int wrong = 0;

    if (!screen_snapshot(&s))
        return false;
    if (s.width == width && s.height == height)
        for (size_t i = 0; i < (size_t)width * (size_t)height; i++) {
            const uint16_t color = palette[i % (size_t)width / 16 % 16 + i / (size_t)width / 16 % 16 * 16];

            wrong += !is_color(s.rgb + i * 3, (uint8_t)((color >> 8) * 17), (uint8_t)((color >> 4 & 15) * 17),
                               (uint8_t)((color & 15) * 17));
        }
    else
        wrong = 1;
    free(s.rgb);
    return wrong == 0;
}

static void put(unsigned place, const char *what)
{
    for (; *what; what++)
        cells[place++] = (TextCell){ .character = (uint8_t)*what, .ink = 11, .paper = 4 };
}

/* ---- Kshell, with this test as its terminal ---- */

static void take_terminal(void)
{
    int in[2];

    real_output = dup(STDOUT_FILENO);
    CHECK(pipe2(in, O_CLOEXEC) == 0);
    dup2(in[0], STDIN_FILENO);
    dup2(open("/dev/null", O_WRONLY | O_CLOEXEC), STDOUT_FILENO);
    to_kshell = in[1];
}

static bool kshell_has_screen(void)
{
    Device *d;

    lock(&screen_lock);
    d = screen_showing_text();
    unlock(&screen_lock);
    return !d && !text_shows() && !black_shows() && !(pixels && picture_shows());
}

static void use_kshell(void)
{
    kshell_ask();
    WAIT_SOON(kshell_has_screen());
    CHECK(kshell_has_screen());
    put(5 * COLUMNS, "While kshell was open");
    CHECK(block_flush(text, NULL) == OK && kshell_has_screen());
    CHECK(write(to_kshell, "exit\n", 5) == 5);
}

/* ---- */

static void test_picture(void)
{
    Block *colors, *old;
    void *memory = NULL;

    set_text_mode(false);
    CHECK(block_open("/dev/screen/palette", OPEN_WRITE, &colors) == OK && block_map(colors, &memory) == OK);
    palette = memory;
    open_picture();
    if (!pixels || !palette)
        return;
    draw();
    WAIT_SOON(picture_shows());
    CHECK(picture_shows());
    CHECK(block_write(colors, 2 * 17, &(uint16_t){ 0xf80 }, 2, NULL) == OK); /* it shows at the next frame */
    WAIT_SOON(picture_shows());
    CHECK(picture_shows() && palette[17] == 0xf80);
    use_kshell();
    WAIT_SOON(picture_shows());
    CHECK(picture_shows());

    old = pixels_block;
    CHECK(db_set_int(settings, "width", 800) == OK && db_set_int(settings, "height", 600) == OK);
    CHECK(db_flush(settings) == OK);
    CHECK(block_flush(old, NULL) == ERROR_GONE && pixels[0] == 0 && pixels[800 * 600 - 1] == 0);
    open_picture();
    CHECK(width == 800 && height == 600);
    draw();
    WAIT_SOON(picture_shows());
    CHECK(picture_shows());
    CHECK(block_close(old) == OK && block_close(pixels_block) == OK && block_close(colors) == OK);
}

/* ---- Two pictures, and a program that swaps them ---- */

static atomic_int ended;

static void count_end(int number, const ProcessEnd *end, void *arg)
{
    (void)number;
    (void)end;
    (void)arg;
    atomic_fetch_add(&ended, 1);
}

static int start_swapper(void)
{
    size_t size;
    void *file = program_file("swap-pictures", &size);
    int number = 0;

    CHECK(process_start_file("swapper", file, size, NULL, count_end, NULL, &number) == CODE_OK);
    mem_free(file);
    return number;
}

static unsigned count_swaps(void)
{
    lock(&screen_lock);
    unsigned swaps = screen_state.swaps;
    unlock(&screen_lock);
    return swaps;
}

/* Is what the monitor shows of one color, all of it? */
static bool snapshot_is_whole(void)
{
    Snapshot s;
    size_t i = 1;

    if (!screen_snapshot(&s))
        return false;
    const size_t count = (size_t)s.width * s.height;
    while (i < count && memcmp(s.rgb, s.rgb + 3 * i, 3) == 0)
        i++;
    free(s.rgb);
    return i == count;
}

/* The same of a screenshot, whose first color is then in *color. */
static bool screenshot_is_whole(uint8_t *color)
{
    Block *screenshot;
    void *memory = NULL;
    size_t i = 1;
    const size_t count = (size_t)(width * height);

    if (block_open("/dev/screen/screenshot", OPEN_READ, &screenshot) != OK)
        return false;
    if (block_map(screenshot, &memory) == OK) {
        const uint8_t *bytes = memory;

        *color = bytes[0];
        while (i < count && bytes[i] == bytes[0])
            i++;
    }
    return block_close(screenshot) == OK && i == count;
}

static void ignore_added(Device *d) { (void)d; }
static void ignore_removed(Device *d, bool restarting)
{
    (void)d;
    (void)restarting;
}
static GraphicsEvents borrower = {
    .common = { "graphics", ignore_added, ignore_removed },
    .frame_event = ignore_added,
    .drawn_event = ignore_added,
};

static void test_swaps(void)
{
    enum { SNAPSHOTS = 100, SCREENSHOTS = 20 };
    int whole = 0, whole_screenshots = 0, colors = 0;
    uint8_t color = 0, last = 0;

    const int number = start_swapper();
    WAIT_SOON(count_swaps() > 2 || atomic_load(&ended));
    CHECK(atomic_load(&ended) == 0);
    if (atomic_load(&ended))
        return;
    for (int i = 0; i < SNAPSHOTS; i++) {
        whole += snapshot_is_whole();
        thread_sleep(7); /* not in step with the frames */
    }
    CHECK(whole == SNAPSHOTS);
    for (int i = 0; i < SCREENSHOTS; i++) {
        whole_screenshots += screenshot_is_whole(&color);
        colors += color != last;
        last = color;
        const unsigned swaps = count_swaps();
        WAIT_SOON(count_swaps() > swaps); /* it goes on after each */
    }
    CHECK(whole_screenshots == SCREENSHOTS && colors > SCREENSHOTS / 2);

    /* Ended while it waits for a frame, which doesn't come. */
    devices_borrow(&borrower.common);
    thread_sleep(50);
    const unsigned swaps = count_swaps();
    thread_sleep(50);
    CHECK(count_swaps() == swaps && atomic_load(&ended) == 0);
    CHECK(process_end(number) == OK);
    WAIT_SOON(atomic_load(&ended) == 1);
    CHECK(atomic_load(&ended) == 1);
    devices_return(&borrower.common);
}

static void failed_here(void)
{
    dup2(real_output, STDOUT_FILENO);
    test_end();
}

void kernel_main(void)
{
    static Driver *const drivers[] = { &graphics_driver.common, NULL };
    void *memory = NULL;
    int64_t columns = 0;

    processes_init();
    resolver_init();
    process_folder_init();
    ramdisk_init();
    screen_module_init();
    drivers_start(drivers);
    take_terminal();
    kshell_init();
    CHECK(db_open("/dev/screen/settings", OPEN_WRITE, &settings, NULL, 0) == OK);
    WAIT_SOON(db_get_int(settings, "text_columns", &columns) == OK && columns == COLUMNS);
    CHECK(columns == COLUMNS);
    CHECK(block_open("/dev/screen/text", OPEN_WRITE, &text) == OK && block_map(text, &memory) == OK);
    if (!memory)
        failed_here();
    cells = memory;
    WAIT_SOON(black_shows()); /* the signal is there from the start */
    CHECK(black_shows());

    put(0, "First");
    put(COLUMNS * ROWS - 4, "Last");
    CHECK(block_flush(text, NULL) == OK && black_shows());
    set_text_mode(true);
    CHECK(text_shows());
    put(3 * COLUMNS + 7, "More");
    CHECK(!text_shows());
    CHECK(block_flush(text, NULL) == OK && text_shows());

    use_kshell();
    WAIT_SOON(text_shows());
    CHECK(text_shows());

    set_text_mode(false);
    CHECK(black_shows());
    use_kshell();
    WAIT_SOON(black_shows());
    CHECK(black_shows());
    set_text_mode(true);
    CHECK(text_shows());

    CHECK(driver_restart(&graphics_driver.common) == OK);
    WAIT_SOON(text_shows());
    CHECK(text_shows());
    test_picture();
    test_swaps();

    CHECK(block_close(text) == OK && db_close(settings) == OK);
    dup2(real_output, STDOUT_FILENO);
    drivers_stop();
    test_end();
}
