/* The emulator's graphics driver, through graphics.h. */
#include "devices/graphics.h"

#include <stdlib.h>

#include "kernel.h"
#include "pc.h"
#include "test.h"

static Lock module_lock;
static Device *current;
static atomic_int frames, drawn;
static atomic_bool hold_frames; /* keeps the driver's thread inside a frame event */
static atomic_bool held;

static Device *get(void)
{
    lock(&module_lock);
    Device *d = current;
    unlock(&module_lock);
    return d;
}

static void added_event(Device *d)
{
    Framebuffer f;
    Rectangle all = { 0, 0, 800, 600 };

    /* A module may use the screen from its first moment. */
    CHECK(graphics_set_mode(d, 800, 600, 256, 1, &f) == OK);
    CHECK(graphics_fill(d, 0, &all, 1) == OK);
    lock(&module_lock);
    current = d;
    unlock(&module_lock);
}

static void removed_event(Device *d, bool restarting)
{
    (void)d;
    (void)restarting;
    lock(&module_lock);
    current = NULL;
    unlock(&module_lock);
}

static void frame_event(Device *d)
{
    (void)d;
    atomic_fetch_add(&frames, 1);
    while (atomic_load(&hold_frames)) {
        atomic_store(&held, true);
        thread_sleep(1);
    }
    atomic_store(&held, false);
}

static void drawn_event(Device *d)
{
    (void)d;
    atomic_fetch_add(&drawn, 1);
}

static GraphicsEvents events = {
    .common = { "graphics", added_event, removed_event },
    .frame_event = frame_event,
    .drawn_event = drawn_event,
};

#define WAIT_FOR(condition) \
    while (!(condition))    \
    thread_sleep(1)

static void wait_for_frames(int count)
{
    int end = atomic_load(&frames) + count;

    WAIT_FOR(atomic_load(&frames) >= end);
}

static void hold(void)
{
    atomic_store(&hold_frames, true);
    WAIT_FOR(atomic_load(&held));
}

static void let_go(void)
{
    atomic_store(&hold_frames, false);
}

/* The red of a pixel shown: enough, since the tests' colors differ in it. -1: no picture. */
static int shown_red(unsigned x, unsigned y)
{
    Snapshot s;

    if (!screen_snapshot(&s))
        return -1;
    int red = s.rgb[(y * s.width + x) * 3];
    free(s.rgb);
    return red;
}

static void test_start(void)
{
    CHECK(shown_red(0, 0) == -1);
    drivers_start(platform_drivers);
    CHECK(get() != NULL);
    WAIT_FOR(atomic_load(&drawn) == 1); /* the fill of added_event */
}

static void test_modes(void)
{
    GraphicsMode list[8];
    Framebuffer f = { 0 }, before;
    unsigned count = 0;
    Device *d = get();

    CHECK(graphics_modes(d, NULL, 0, &count) == OK && count == 3);
    CHECK(graphics_modes(d, list, 1, &count) == OK && count == 3);
    CHECK(list[0].width == 960 && list[0].height == 540 && list[0].colors == 256);
    CHECK(graphics_modes(d, list, 8, &count) == OK && count == 3);
    for (unsigned i = 0; i < count; i++) {
        CHECK(list[i].monitor == MONITOR_ACCEPTS);
        CHECK(graphics_set_mode(d, list[i].width, list[i].height, 256, 2, &f) == OK);
        CHECK(f.bytes_per_line >= list[i].width && f.pixels && f.second);
        CHECK(graphics_set_mode(d, list[i].width, list[i].height, 256, 1, &f) == OK);
        CHECK(f.pixels && !f.second);
    }

    f.pixels[0] = 42;
    before = f;
    CHECK(graphics_set_mode(d, 640, 480, 256, 1, &f) == ERROR_BAD_REQUEST);
    CHECK(graphics_set_mode(d, 960, 540, 16, 1, &f) == ERROR_BAD_REQUEST);
    CHECK(graphics_set_mode(d, 960, 540, 256, 0, &f) == ERROR_BAD_REQUEST);
    CHECK(graphics_set_mode(d, 960, 540, 256, 3, &f) == ERROR_BAD_REQUEST);
    CHECK(f.pixels == before.pixels && f.pixels[0] == 42);

    /* More than the 32 MB in all, if any were lost. */
    for (int i = 0; i < 100; i++)
        CHECK(graphics_set_mode(d, 960, 540, 256, 2, &f) == OK);
}

static void test_no_memory(void)
{
    static void *blocks[64];
    Framebuffer f, big;
    int count = 0;
    Device *d = get();

    CHECK(graphics_set_mode(d, 848, 480, 256, 1, &f) == OK);
    f.pixels[7] = 42;
    while (count < 64 && (blocks[count] = mem_alloc(512 * 1024)))
        count++;
    CHECK(count < 64);
    CHECK(graphics_set_mode(d, 960, 540, 256, 2, &big) == ERROR_NO_MEMORY);
    CHECK(f.pixels[7] == 42);
    CHECK(graphics_show_picture(d, 1) == ERROR_BAD_REQUEST); /* still the old mode, with one */
    while (count > 0)
        mem_free(blocks[--count]);
}

static void test_copy_and_fill(void)
{
    static uint8_t from[20 * 10];
    Framebuffer f;
    Device *d = get();
    int before = atomic_load(&drawn);
    size_t wrong = 0;

    CHECK(graphics_set_mode(d, 960, 540, 256, 2, &f) == OK);
    for (size_t i = 0; i < sizeof from; i++)
        from[i] = (uint8_t)(i + 1);

    /* The last corner of picture 1, from a source whose lines are longer. */
    Rectangle corner = { 950, 530, 10, 10 };
    CHECK(graphics_copy(d, from, 20, 1, &corner) == OK);
    WAIT_FOR(atomic_load(&drawn) == before + 1);
    Rectangle left = { 0, 100, 3, 2 };
    CHECK(graphics_fill(d, 0, &left, 9) == OK);
    WAIT_FOR(atomic_load(&drawn) == before + 2);
    for (unsigned y = 0; y < 540; y++)
        for (unsigned x = 0; x < 960; x++) {
            uint8_t first = x < 3 && (y == 100 || y == 101) ? 9 : 0;
            uint8_t second = x >= 950 && y >= 530 ? from[(y - 530) * 20 + x - 950] : 0;
            wrong += f.pixels[y * f.bytes_per_line + x] != first;
            wrong += f.second[y * f.bytes_per_line + x] != second;
        }
    CHECK(wrong == 0);

    Rectangle wide = { 951, 0, 10, 1 }, tall = { 0, 531, 1, 10 }, far = { 65535, 0, 65535, 1 };
    CHECK(graphics_fill(d, 0, &wide, 1) == ERROR_BAD_REQUEST);
    CHECK(graphics_fill(d, 0, &tall, 1) == ERROR_BAD_REQUEST);
    CHECK(graphics_copy(d, from, 20, 0, &far) == ERROR_BAD_REQUEST);
    CHECK(graphics_fill(d, 2, &left, 1) == ERROR_BAD_REQUEST);

    /* One at a time; a new mode ends it, and its event still comes, once. */
    hold();
    CHECK(graphics_fill(d, 0, &left, 1) == OK);
    CHECK(graphics_fill(d, 0, &left, 2) == ERROR_BAD_REQUEST);
    CHECK(graphics_set_mode(d, 960, 540, 256, 1, &f) == OK);
    CHECK(f.pixels[100 * f.bytes_per_line] == 0);
    let_go();
    wait_for_frames(3);
    CHECK(atomic_load(&drawn) == before + 3);
}

static void test_changes_at_a_frame(void)
{
    static Color all[256];
    Color red[2] = { { 255, 0, 0 }, { 120, 0, 0 } };
    Rectangle rectangle = { 10, 10, 5, 5 }, outside = { 956, 0, 5, 5 };
    Framebuffer f;
    Device *d = get();

    CHECK(graphics_set_mode(d, 960, 540, 256, 2, &f) == OK);
    memset(f.second, 255, 960 * 540);
    CHECK(shown_red(12, 12) == 0);
    CHECK(graphics_set_palette(d, 255, 2, red) == ERROR_BAD_REQUEST);
    CHECK(graphics_set_palette(d, 256, 1, red) == ERROR_BAD_REQUEST);
    CHECK(graphics_show_picture(d, 2) == ERROR_BAD_REQUEST);
    CHECK(graphics_set_rectangle_palette(d, &outside, all) == ERROR_BAD_REQUEST);

    hold();
    CHECK(graphics_set_palette(d, 0, 1, &red[1]) == OK);
    CHECK(shown_red(12, 12) == 0);
    let_go();
    wait_for_frames(2);
    CHECK(shown_red(12, 12) == 7 * 17); /* 120, rounded to 4 bits */

    hold();
    CHECK(graphics_set_palette(d, 255, 1, red) == OK);
    CHECK(graphics_show_picture(d, 1) == OK);
    CHECK(shown_red(12, 12) == 7 * 17);
    let_go();
    wait_for_frames(2);
    CHECK(shown_red(12, 12) == 255);

    all[255].red = 0x22;
    CHECK(graphics_set_rectangle_palette(d, &rectangle, all) == OK);
    wait_for_frames(2);
    CHECK(shown_red(10, 10) == 0x22 && shown_red(14, 14) == 0x22);
    CHECK(shown_red(9, 10) == 255 && shown_red(15, 14) == 255 && shown_red(14, 15) == 255);
    CHECK(graphics_set_rectangle_palette(d, NULL, NULL) == OK);
    wait_for_frames(2);
    CHECK(shown_red(12, 12) == 255);
}

static void test_frame_rate(void)
{
    int before = atomic_load(&frames);
    uint64_t start_us = time_now_us();

    while (time_now_us() - start_us < 1000000)
        thread_sleep(10);
    int count = atomic_load(&frames) - before;
    CHECK(count > 40 && count <= 62); /* a busy PC loses some */
}

static void release_after_restart_began(void *arg)
{
    PartStatus s;

    (void)arg;
    do {
        thread_sleep(1);
        part_status(&graphics_driver.common.part, &s);
    } while (s.phase != PART_RESTARTING);
    thread_sleep(20);
    let_go();
}

static void test_restart(void)
{
    Rectangle r = { 0, 0, 800, 540 }; /* fits the mode before and the one after */
    int before;

    hold();
    CHECK(graphics_fill(get(), 0, &r, 3) == OK); /* in progress when the driver stops */
    CHECK(thread_create("release", release_after_restart_began, NULL, 4096, PRIORITY_NORMAL));
    CHECK(driver_restart(&graphics_driver.common) == OK);

    /* added_event set a mode and filled it. */
    before = atomic_load(&frames);
    WAIT_FOR(atomic_load(&frames) > before + 1);
    CHECK(shown_red(0, 0) == 0);
    before = atomic_load(&drawn);
    CHECK(graphics_fill(get(), 0, &r, 3) == OK);
    WAIT_FOR(atomic_load(&drawn) == before + 1);
}

/* ---- Somebody who borrows the screen while the module is copying ---- */

static atomic_int borrower_frames, borrower_drawn;
static Device *_Atomic borrowed;
static Framebuffer borrower_framebuffer;

static void borrower_added_event(Device *d)
{
    CHECK(graphics_set_mode(d, 960, 540, 256, 1, &borrower_framebuffer) == OK);
    atomic_store(&borrowed, d);
}

static void borrower_removed_event(Device *d, bool restarting)
{
    CHECK(d == atomic_load(&borrowed) && restarting);
    atomic_store(&borrowed, NULL);
}

static void borrower_frame_event(Device *d)
{
    if (d == atomic_load(&borrowed))
        atomic_fetch_add(&borrower_frames, 1);
}

/* Also of the module's fill, which it didn't ask for. */
static void borrower_drawn_event(Device *d)
{
    (void)d;
    atomic_fetch_add(&borrower_drawn, 1);
}

static GraphicsEvents borrower = {
    .common = { "graphics", borrower_added_event, borrower_removed_event },
    .frame_event = borrower_frame_event,
    .drawn_event = borrower_drawn_event,
};

static void test_borrow(void)
{
    static uint8_t from[800 * 540];
    Rectangle r = { 0, 0, 800, 540 };
    int drawn_before = atomic_load(&drawn);

    memset(from, 3, sizeof from);
    hold(); /* the module's frame event still runs, and its copy waits behind it */
    CHECK(graphics_copy(get(), from, 800, 0, &r) == OK);
    devices_borrow(&borrower.common);
    Device *d = atomic_load(&borrowed);
    CHECK(d != NULL && get() == NULL);
    CHECK(borrower_framebuffer.pixels[0] == 0); /* the copy went to the old picture */
    let_go();
    WAIT_FOR(atomic_load(&borrower_frames) > 1);
    CHECK(atomic_load(&drawn) == drawn_before && atomic_load(&borrower_drawn) == 1);
    CHECK(borrower_framebuffer.pixels[0] == 0);
    CHECK(graphics_fill(d, 0, &r, 3) == OK);
    WAIT_FOR(atomic_load(&borrower_drawn) == 2);
    CHECK(borrower_framebuffer.pixels[0] == 3);

    /* The module sets its mode again and fills, as after a restart. */
    devices_return(&borrower.common);
    CHECK(get() == d && atomic_load(&borrowed) == NULL);
    WAIT_FOR(atomic_load(&drawn) == drawn_before + 1);
    int frames_before = atomic_load(&borrower_frames);
    wait_for_frames(2);
    CHECK(atomic_load(&borrower_frames) == frames_before);
}

static GraphicsMode crash_mode;
static Framebuffer crashed;

static Error crash(uint16_t width, uint16_t height, void *memory, size_t size)
{
    static const Color palette[6] = { [5] = { 0x55, 0, 0 } };

    crash_mode = (GraphicsMode){ .width = width, .height = height, .colors = 256 };
    return graphics_driver.crash_graphics_set_mode(&crash_mode, palette, 6, memory, size, &crashed);
}

/* Last: from then on the screen is the crash call's. */
static void test_crash_call(void)
{
    static uint8_t memory[800 * 600];

    CHECK(crash(640, 480, NULL, 0) == ERROR_BAD_REQUEST);
    CHECK(crash(960, 540, NULL, 0) == ERROR_NO_MEMORY); /* it is 800x600 */
    CHECK(crash(800, 600, memory, sizeof memory - 1) == ERROR_NO_MEMORY);
    CHECK(crash(800, 600, (void *)8, sizeof memory) == ERROR_NO_MEMORY);
    CHECK(shown_red(0, 0) == -1);

    /* In the old framebuffer. */
    CHECK(crash(848, 480, NULL, 0) == OK);
    crashed.pixels[0] = 0;
    crashed.pixels[crashed.bytes_per_line + 1] = 5;
    CHECK(shown_red(0, 0) == 0 && shown_red(1, 1) == 0x55);
    crashed.pixels[1] = 6; /* a color after those of the palette */
    CHECK(shown_red(1, 0) == 0);

    /* In the mode it had. */
    CHECK(crash(0, 0, NULL, 0) == OK);
    CHECK(crash_mode.width == 800 && crash_mode.height == 600 && crash_mode.colors == 256);
    CHECK(crashed.bytes_per_line == 800);

    CHECK(crash(800, 600, memory, sizeof memory) == OK);
    CHECK(crashed.pixels == memory && !crashed.second && crashed.bytes_per_line == 800);
    memory[800 * 600 - 1] = 5;
    CHECK(shown_red(799, 599) == 0x55 && shown_red(0, 0) == 0);
}

void kernel_main(void)
{
    lock_init(&module_lock);
    events_register(&events.common);
    test_start();
    test_modes();
    test_no_memory();
    test_copy_and_fill();
    test_changes_at_a_frame();
    test_frame_rate();
    test_restart();
    test_borrow();
    CHECK(graphics_set_palette(get(), 5, 1, &(Color){ 0x55, 0, 0 }) == OK);
    wait_for_frames(2);
    drivers_stop();
    CHECK(shown_red(0, 0) == -1);
    int before = atomic_load(&frames);
    thread_sleep(50);
    CHECK(atomic_load(&frames) == before);
    test_crash_call();
    test_end();
}
