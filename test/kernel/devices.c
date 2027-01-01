/* The headers of graphics, keyboard, mouse and disk, with a fake driver and module. */
#include "devices.h"

#include <inttypes.h>

#include "devices/disk.h"
#include "devices/keyboard.h"
#include "devices/mouse.h"
#include "devices/graphics.h"
#include "kernel.h"

/* ---- Graphics ---- */

static uint8_t pixels[4];
static const Color colors[2] = { { 1, 2, 3 }, { 4, 5, 6 } };
static const Rectangle rectangle = { 1, 2, 3, 4 };

static Error modes(Device *d, GraphicsMode *list, unsigned size, unsigned *count)
{
    (void)d;
    NOTE("modes %u", size);
    list[0] = (GraphicsMode){ .width = 960, .height = 540, .colors = 256,
                             .monitor = MONITOR_ACCEPTS };
    *count = 3;
    return OK;
}

static Error set_mode(Device *d, uint16_t width, uint16_t height, uint16_t count,
                      unsigned pictures, Framebuffer *out)
{
    (void)d;
    NOTE("set_mode %u %u %u %u", width, height, count, pictures);
    *out = (Framebuffer){ .pixels = pixels, .bytes_per_line = 2 };
    return OK;
}

static Error current_mode(Device *d, GraphicsMode *mode, unsigned *pictures, Framebuffer *out)
{
    (void)d;
    NOTE("current_mode");
    *mode = (GraphicsMode){ .width = 800 };
    *pictures = 2;
    *out = (Framebuffer){ .pixels = pixels };
    return OK;
}

static Error palette(Device *d, void **memory, size_t *size)
{
    (void)d;
    NOTE("palette");
    *memory = pixels;
    *size = sizeof pixels;
    return OK;
}

static Error show_picture(Device *d, unsigned picture)
{
    (void)d;
    NOTE("show_picture %u", picture);
    return OK;
}

static Error set_palette(Device *d, unsigned first, unsigned count, const Color *list)
{
    (void)d;
    NOTE("set_palette %u %u %u", first, count, list[1].green);
    return ERROR_BAD_REQUEST;
}

static Error set_game_rectangle(Device *d, const GameRectangle *game, const Color *list)
{
    (void)d;
    NOTE("set_game_rectangle %d %u %u", game->x, game->key, list[0].blue);
    return OK;
}

static Error copy(Device *d, const uint8_t *from, uint32_t bytes_per_line, unsigned picture,
                  const Rectangle *to, int transparent)
{
    (void)d;
    NOTE("copy %d %" PRIu32 " %u %u %d", from == pixels, bytes_per_line, picture, to->width,
         transparent);
    return OK;
}

static Error fill(Device *d, unsigned picture, const Rectangle *r, uint8_t color)
{
    (void)d;
    NOTE("fill %u %u %u", picture, r->x, color);
    return OK;
}

static GraphicsDriver graphics = {
    .common = { .part = { .name = "graphics" }, .type = "graphics" },
    .modes = modes,
    .set_mode = set_mode,
    .current_mode = current_mode,
    .show_picture = show_picture,
    .palette = palette,
    .set_palette = set_palette,
    .set_game_rectangle = set_game_rectangle,
    .copy = copy,
    .fill = fill,
};

/* Without the optional functions. */
static GraphicsDriver simple_graphics = {
    .common = { .part = { .name = "simple" }, .type = "graphics" },
    .modes = modes,
    .set_mode = set_mode,
    .current_mode = current_mode,
    .show_picture = show_picture,
    .copy = copy,
};

static void frame_event(Device *d) { NOTE("frame %s", d->name); }
static void drawn_event(Device *d) { NOTE("drawn %s", d->name); }

static GraphicsEvents graphics_events = {
    .common = { .type = "graphics" },
    .frame_event = frame_event,
    .drawn_event = drawn_event,
};

static void test_graphics(void)
{
    Device device = { .driver = &graphics.common, .name = "A" }, *d = &device;
    Device simple_device = { .driver = &simple_graphics.common }, *simple = &simple_device;
    GraphicsMode mode;
    Framebuffer framebuffer;
    unsigned count;
    void *memory;
    size_t size;

    CALLS(graphics_modes(d, &mode, 1, &count), OK, "modes 1");
    CHECK(count == 3 && mode.width == 960 && mode.monitor == MONITOR_ACCEPTS);
    CALLS(graphics_set_mode(d, 960, 540, 256, 2, &framebuffer), OK, "set_mode 960 540 256 2");
    CHECK(framebuffer.pixels == pixels && !framebuffer.second);
    CALLS(graphics_current_mode(d, &mode, &count, &framebuffer), OK, "current_mode");
    CHECK(mode.width == 800 && count == 2 && framebuffer.bytes_per_line == 0);
    CALLS(graphics_palette(d, &memory, &size), OK, "palette");
    CHECK(memory == pixels && size == sizeof pixels);
    CALLS(graphics_show_picture(d, 1), OK, "show_picture 1");
    CALLS(graphics_set_palette(d, 7, 2, colors), ERROR_BAD_REQUEST, "set_palette 7 2 5");
    static const GameRectangle game = { .pixels = pixels, .x = -5, .key = 7 };
    CALLS(graphics_set_game_rectangle(d, &game, colors), OK, "set_game_rectangle -5 7 3");
    CALLS(graphics_copy(d, pixels, 640, 1, &rectangle, NO_TRANSPARENT), OK, "copy 1 640 1 3 -1");
    CALLS(graphics_fill(d, 1, &rectangle, 9), OK, "fill 1 1 9");
    CALLS(graphics_show_picture(simple, 0), OK, "show_picture 0");
    CALLS(graphics_set_game_rectangle(simple, NULL, NULL), ERROR_NOT_SUPPORTED, "");
    CALLS(graphics_palette(simple, &memory, &size), ERROR_NOT_SUPPORTED, "");
    CALLS(graphics_set_palette(simple, 0, 2, colors), ERROR_NOT_SUPPORTED, "");
    CALLS(graphics_fill(simple, 0, &rectangle, 0), ERROR_NOT_SUPPORTED, "");

    NOTES(graphics_frame_event(d), "");
    NOTES(graphics_drawn_event(d), "");
    events_register(&graphics_events.common);
    NOTES(graphics_frame_event(d), "frame A");
    NOTES(graphics_drawn_event(d), "drawn A");
}

/* ---- Keyboard ---- */

static Error set_lights(Device *d, unsigned lights)
{
    NOTE("set_lights %s %u", d->name, lights);
    return OK;
}

static KeyboardDriver keyboard = {
    .common = { .part = { .name = "keyboard" }, .type = "keyboard" },
    .set_lights = set_lights,
};
static KeyboardDriver simple_keyboard = {
    .common = { .part = { .name = "simple" }, .type = "keyboard" },
};

static void key_event(Device *d, uint16_t key, bool pressed)
{
    NOTE("key %s %u %d", d->name, key, pressed);
}

static KeyboardEvents keyboard_events = {
    .common = { .type = "keyboard" },
    .key_event = key_event,
};

static void test_keyboard(void)
{
    Device device = { .driver = &keyboard.common, .name = "A" }, *d = &device;
    Device simple = { .driver = &simple_keyboard.common };

    CALLS(keyboard_set_lights(d, LIGHT_NUM_LOCK | LIGHT_SCROLL_LOCK), OK, "set_lights A 5");
    CALLS(keyboard_set_lights(&simple, LIGHT_CAPS_LOCK), ERROR_NOT_SUPPORTED, "");

    NOTES(keyboard_key_event(d, 4, true), "");
    events_register(&keyboard_events.common);
    NOTES(keyboard_key_event(d, 4, true), "key A 4 1");
}

/* ---- Mouse ---- */

static MouseDriver mouse = { .common = { .part = { .name = "mouse" }, .type = "mouse" } };

static void move_event(Device *d, int x, int y) { NOTE("move %s %d %d", d->name, x, y); }
static void wheel_event(Device *d, int steps) { NOTE("wheel %s %d", d->name, steps); }
static void button_event(Device *d, unsigned button, bool pressed)
{
    NOTE("button %s %u %d", d->name, button, pressed);
}

static MouseEvents mouse_events = {
    .common = { .type = "mouse" },
    .move_event = move_event,
    .button_event = button_event,
    .wheel_event = wheel_event,
};

static void test_mouse(void)
{
    Device device = { .driver = &mouse.common, .name = "A" }, *d = &device;

    NOTES(mouse_move_event(d, 1, 2), "");
    NOTES(mouse_button_event(d, 1, true), "");
    NOTES(mouse_wheel_event(d, 1), "");
    events_register(&mouse_events.common);
    NOTES(mouse_move_event(d, -3, 4), "move A -3 4");
    NOTES(mouse_button_event(d, 2, false), "button A 2 0");
    NOTES(mouse_wheel_event(d, -1), "wheel A -1");
}

/* ---- Disk ---- */

static char sector[512];

static Error disk_info(Device *d, DiskInfo *info)
{
    (void)d;
    NOTE("describe");
    *info = (DiskInfo){ .sector_size = 512, .sectors = 1ull << 33, .name = "SC32G" };
    return OK;
}

static Error read(Device *d, uint64_t first, uint32_t count, void *to)
{
    (void)d;
    NOTE("read %" PRIu64 " %" PRIu32 " %d", first, count, to == sector);
    return ERROR_DISK_DAMAGED;
}

static Error write(Device *d, uint64_t first, uint32_t count, const void *from)
{
    (void)d;
    NOTE("write %" PRIu64 " %" PRIu32 " %d", first, count, from == sector);
    return OK;
}

static Error flush(Device *d)
{
    (void)d;
    NOTE("flush");
    return OK;
}

static DiskDriver disk = {
    .common = { .part = { .name = "disk" }, .type = "disk" },
    .describe = disk_info,
    .read = read,
    .write = write,
    .flush = flush,
};

static DiskEvents disk_events = { .common = { .type = "disk" } };

static void test_disk(void)
{
    Device device = { .driver = &disk.common }, *d = &device;
    DiskInfo info;

    events_register(&disk_events.common);
    CALLS(disk_describe(d, &info), OK, "describe");
    CHECK(info.sectors == 1ull << 33 && strcmp(info.name, "SC32G") == 0);
    CALLS(disk_read(d, 1ull << 32, 1, sector), ERROR_DISK_DAMAGED, "read 4294967296 1 1");
    CALLS(disk_write(d, 8, 1, sector), OK, "write 8 1 1");
    CALLS(disk_flush(d), OK, "flush");
    CHECK(!disk.check && !disk.crash_disk_describe && !disk.crash_disk_read &&
          !disk.crash_disk_write);
}

void kernel_main(void)
{
    test_graphics();
    test_keyboard();
    test_mouse();
    test_disk();
    test_end();
}
