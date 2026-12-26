/* The headers of screen, keyboard, mouse, disk and serial, with a fake driver and module. */
#include "devices.h"

#include <inttypes.h>

#include "devices/disk.h"
#include "devices/keyboard.h"
#include "devices/mouse.h"
#include "devices/screen.h"
#include "devices/serial.h"
#include "kernel.h"

/* ---- Screen ---- */

static uint8_t pixels[4];
static const Color colors[2] = { { 1, 2, 3 }, { 4, 5, 6 } };
static const Rectangle rectangle = { 1, 2, 3, 4 };

static Error modes(Device *d, ScreenMode *list, unsigned size, unsigned *count)
{
    (void)d;
    NOTE("modes %u", size);
    list[0] = (ScreenMode){ 960, 540, 256, MONITOR_ACCEPTS };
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

static Error set_rectangle_palette(Device *d, const Rectangle *r, const Color *list)
{
    (void)d;
    NOTE("set_rectangle_palette %u %u", r->height, list[0].blue);
    return OK;
}

static Error copy(Device *d, const uint8_t *from, uint32_t bytes_per_line, unsigned picture,
                  const Rectangle *to)
{
    (void)d;
    NOTE("copy %d %" PRIu32 " %u %u", from == pixels, bytes_per_line, picture, to->width);
    return OK;
}

static Error fill(Device *d, unsigned picture, const Rectangle *r, uint8_t color)
{
    (void)d;
    NOTE("fill %u %u %u", picture, r->x, color);
    return OK;
}

static Error crash_screen_set_mode(ScreenMode *mode, const Color *palette, unsigned count,
                                   void *memory, size_t size, Framebuffer *out)
{
    (void)out;
    NOTE("crash %u %u %d %u %d %zu", mode->width, mode->height, palette == colors, count,
         memory == NULL, size);
    return ERROR_NO_MEMORY;
}

static ScreenDriver screen = {
    .common = { .part = { .name = "screen" }, .type = DEVICE_SCREEN },
    .modes = modes,
    .set_mode = set_mode,
    .show_picture = show_picture,
    .set_palette = set_palette,
    .set_rectangle_palette = set_rectangle_palette,
    .copy = copy,
    .fill = fill,
    .crash_screen_set_mode = crash_screen_set_mode,
};

/* Without the optional functions. */
static ScreenDriver simple_screen = {
    .common = { .part = { .name = "simple" }, .type = DEVICE_SCREEN },
    .modes = modes,
    .set_mode = set_mode,
    .show_picture = show_picture,
    .set_palette = set_palette,
};

static void frame_event(Device *d) { NOTE("frame %s", d->name); }
static void drawn_event(Device *d) { NOTE("drawn %s", d->name); }

static ScreenEvents screen_events = {
    .common = { .type = DEVICE_SCREEN },
    .frame_event = frame_event,
    .drawn_event = drawn_event,
};

static void test_screen(void)
{
    Device device = { .driver = &screen.common, .name = "A" }, *d = &device;
    Device simple_device = { .driver = &simple_screen.common }, *simple = &simple_device;
    ScreenMode mode;
    Framebuffer framebuffer;
    unsigned count;

    CALLS(screen_modes(d, &mode, 1, &count), OK, "modes 1");
    CHECK(count == 3 && mode.width == 960 && mode.monitor == MONITOR_ACCEPTS);
    CALLS(screen_set_mode(d, 960, 540, 256, 2, &framebuffer), OK, "set_mode 960 540 256 2");
    CHECK(framebuffer.pixels == pixels && !framebuffer.second);
    CALLS(screen_show_picture(d, 1), OK, "show_picture 1");
    CALLS(screen_set_palette(d, 7, 2, colors), ERROR_BAD_REQUEST, "set_palette 7 2 5");
    CALLS(screen_set_rectangle_palette(d, &rectangle, colors), OK, "set_rectangle_palette 4 3");
    CALLS(screen_copy(d, pixels, 640, 1, &rectangle), OK, "copy 1 640 1 3");
    CALLS(screen_fill(d, 1, &rectangle, 9), OK, "fill 1 1 9");
    mode = (ScreenMode){ 800, 600, 256, MONITOR_ACCEPTS };
    CALLS(screen.crash_screen_set_mode(&mode, colors, 2, NULL, 0, &framebuffer), ERROR_NO_MEMORY,
          "crash 800 600 1 2 1 0");

    CALLS(screen_show_picture(simple, 0), OK, "show_picture 0");
    CALLS(screen_set_rectangle_palette(simple, NULL, NULL), ERROR_NOT_SUPPORTED, "");
    CALLS(screen_copy(simple, pixels, 1, 0, &rectangle), ERROR_NOT_SUPPORTED, "");
    CALLS(screen_fill(simple, 0, &rectangle, 0), ERROR_NOT_SUPPORTED, "");

    NOTES(screen_frame_event(d), "");
    NOTES(screen_drawn_event(d), "");
    events_register(&screen_events.common);
    NOTES(screen_frame_event(d), "frame A");
    NOTES(screen_drawn_event(d), "drawn A");
}

/* ---- Keyboard ---- */

static Error set_lights(Device *d, unsigned lights)
{
    NOTE("set_lights %s %u", d->name, lights);
    return OK;
}

static KeyboardDriver keyboard = {
    .common = { .part = { .name = "keyboard" }, .type = DEVICE_KEYBOARD },
    .set_lights = set_lights,
};
static KeyboardDriver simple_keyboard = {
    .common = { .part = { .name = "simple" }, .type = DEVICE_KEYBOARD },
};

static void key_event(Device *d, uint16_t key, bool pressed)
{
    NOTE("key %s %u %d", d->name, key, pressed);
}

static KeyboardEvents keyboard_events = {
    .common = { .type = DEVICE_KEYBOARD },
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

static MouseDriver mouse = { .common = { .part = { .name = "mouse" }, .type = DEVICE_MOUSE } };

static void move_event(Device *d, int x, int y) { NOTE("move %s %d %d", d->name, x, y); }
static void wheel_event(Device *d, int steps) { NOTE("wheel %s %d", d->name, steps); }
static void button_event(Device *d, unsigned button, bool pressed)
{
    NOTE("button %s %u %d", d->name, button, pressed);
}

static MouseEvents mouse_events = {
    .common = { .type = DEVICE_MOUSE },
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
    .common = { .part = { .name = "disk" }, .type = DEVICE_DISK },
    .describe = disk_info,
    .read = read,
    .write = write,
    .flush = flush,
};

static DiskEvents disk_events = { .common = { .type = DEVICE_DISK } };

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
    CHECK(!disk.check && !disk.crash_disk_read && !disk.crash_disk_write);
}

/* ---- Serial ---- */

static Error serial_info(Device *d, SerialInfo *info, SerialSettings *now)
{
    (void)d;
    NOTE("describe");
    *info = (SerialInfo){ .min_speed = 300, .max_speed = 3000000 };
    *now = (SerialSettings){ 115200, 8, PARITY_NONE, 1 };
    return OK;
}

static Error set(Device *d, const SerialSettings *s)
{
    (void)d;
    NOTE("set %" PRIu32 " %u %d %u", s->speed, s->data_bits, s->parity, s->stop_bits);
    return OK;
}

static Error send(Device *d, const void *from, size_t size)
{
    (void)d;
    NOTE("send %.*s", (int)size, (const char *)from);
    return OK;
}

static Error crash_serial_send(const void *from, size_t size)
{
    NOTE("crash send %.*s", (int)size, (const char *)from);
    return OK;
}

static Error crash_serial_receive(void *to, size_t size, size_t *got)
{
    (void)to;
    NOTE("crash receive %zu", size);
    *got = 0;
    return OK;
}

static SerialDriver serial = {
    .common = { .part = { .name = "serial" }, .type = DEVICE_SERIAL },
    .describe = serial_info,
    .set = set,
    .send = send,
    .crash_serial_send = crash_serial_send,
    .crash_serial_receive = crash_serial_receive,
};

static void received_event(Device *d, const void *bytes, size_t size)
{
    NOTE("received %s %.*s", d->name, (int)size, (const char *)bytes);
}
static void sent_event(Device *d) { NOTE("sent %s", d->name); }
static void lost_event(Device *d, unsigned bytes) { NOTE("lost %s %u", d->name, bytes); }

static SerialEvents serial_events = {
    .common = { .type = DEVICE_SERIAL },
    .received_event = received_event,
    .sent_event = sent_event,
    .lost_event = lost_event,
};

static void test_serial(void)
{
    Device device = { .driver = &serial.common, .name = "A" }, *d = &device;
    SerialInfo info;
    SerialSettings now;
    char buf[8];
    size_t got = 1;

    CALLS(serial_describe(d, &info, &now), OK, "describe");
    CHECK(info.max_speed == 3000000 && !info.fixed && now.speed == 115200);
    now.parity = PARITY_ODD;
    CALLS(serial_set(d, &now), OK, "set 115200 8 2 1");
    CALLS(serial_send(d, "hello", 4), OK, "send hell");
    CALLS(serial.crash_serial_send("hello", 5), OK, "crash send hello");
    CALLS(serial.crash_serial_receive(buf, sizeof buf, &got), OK, "crash receive 8");
    CHECK(got == 0);

    NOTES(serial_received_event(d, "abc", 3), "");
    NOTES(serial_sent_event(d), "");
    NOTES(serial_lost_event(d, 1), "");
    events_register(&serial_events.common);
    NOTES(serial_received_event(d, "abc", 2), "received A ab");
    NOTES(serial_sent_event(d), "sent A");
    NOTES(serial_lost_event(d, 300), "lost A 300");
}

void kernel_main(void)
{
    test_screen();
    test_keyboard();
    test_mouse();
    test_disk();
    test_serial();
    test_end();
}
