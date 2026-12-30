/* Shows a test picture until it is stopped. test/pc/screenshot.sh takes a screenshot of it and
 * calculates the same picture by itself. */
#include "devices/graphics.h"
#include "kernel.h"
#include "test.h"

#define WIDTH 960
#define HEIGHT 540

static const Rectangle window = { .x = 560, .y = 130, .width = 300, .height = 200 };
static const Rectangle box = { .x = 100, .y = 350, .width = 200, .height = 100 };

static Thread *main_thread;
static atomic_int frames;
static Device *screen;

static void added_event(Device *d) { screen = d; }
static void removed_event(Device *d, bool restarting)
{
    (void)d;
    (void)restarting;
}
static void drawn_event(Device *d) { (void)d; }
static void frame_event(Device *d)
{
    (void)d;
    if (atomic_fetch_add(&frames, 1) == 2)
        thread_wake(main_thread);
}

static GraphicsEvents events = {
    .common = { "graphics", added_event, removed_event },
    .frame_event = frame_event,
    .drawn_event = drawn_event,
};

void kernel_main(void)
{
    static Color colors[256], window_colors[256];
    Framebuffer f;

    main_thread = thread_self();
    events_register(&events.common);
    drivers_start(platform_drivers);
    CHECK(graphics_set_mode(screen, WIDTH, HEIGHT, 256, 1, &f) == OK);

    for (int i = 0; i < 256; i++) {
        colors[i] = (Color){ (uint8_t)i, (uint8_t)(i / 2), (uint8_t)(255 - i) };
        window_colors[i] = (Color){ (uint8_t)(255 - i), 255, (uint8_t)i };
    }
    for (int y = 0; y < HEIGHT; y++)
        for (int x = 0; x < WIDTH; x++)
            f.pixels[(size_t)y * f.bytes_per_line + (size_t)x] =
                (uint8_t)((x * 256 / WIDTH + y * 256 / HEIGHT) / 2);
    CHECK(graphics_fill(screen, 0, &box, 255) == OK);
    CHECK(graphics_set_palette(screen, 0, 256, colors) == OK);
    CHECK(graphics_set_rectangle_palette(screen, &window, window_colors) == OK);

    atomic_store(&frames, 0);
    while (atomic_load(&frames) < 3)
        thread_sleep(FOREVER);
    test_print("picture ready\n");
    if (atomic_load(&test_failures) > 0)
        test_end();
}
