/* The emulator's keyboard and mouse, from the window's events to /dev/keyboard/events and /dev/mouse/events,
 * with the whole kernel. */
#include "driver.h"
#include "kernel.h"
#include "log.h"
#include "part.h"
#include "pc.h"
#include "stream.h"
#include "test.h"

#define EVENTS "/dev/keyboard/events"

static Driver *const drivers[] = { &keyboard_driver.common, &mouse_driver.common, NULL };
static Stream *stream;

static void check_read(int line, const char *expected)
{
    char text[17] = "";
    size_t size = 0;

    CHECK(stream_read(stream, text, 16, &size, SOON_US / 1000) == OK);
    text[size] = '\0';
    if (strcmp(text, expected) != 0)
        test_check(false, __FILE__, line, text);
}
#define READS(expected) check_read(__LINE__, expected)

/* A slow PC must not repeat a key in the middle of the test. */
static void stop_repeats(void)
{
    PartValue value;

    CHECK(part_value_find(part_find("input"), "repeat_rate", &value));
    CHECK(part_value_change(&value, &(ValueData){ .type = VALUE_UNSIGNED }) == OK);
}

void kernel_main(void)
{
    log_start();
    kernel_start(drivers);
    stop_repeats();
    CHECK(stream_open(EVENTS, OPEN_READ, &stream, 0) == OK);
    input_key(225, true);
    input_key(4, true);
    input_key(4, false);
    input_key(225, false);
    READS("LS+s");
    READS("A+s A");
    READS("A-s A");
    READS("LS-");

    input_key(57, true);
    input_key(57, false);
    input_key(4, true);
    READS("CL+");
    READS("CL-");
    READS("A+ A");
    WAIT_SOON(input_lights() == (LIGHT_NUM_LOCK | LIGHT_CAPS_LOCK));
    CHECK(input_lights() == (LIGHT_NUM_LOCK | LIGHT_CAPS_LOCK));

    CHECK(driver_restart(&keyboard_driver.common) == OK); /* what it held is released */
    READS("A- A");
    WAIT_SOON(input_lights() == (LIGHT_NUM_LOCK | LIGHT_CAPS_LOCK));
    CHECK(input_lights() == (LIGHT_NUM_LOCK | LIGHT_CAPS_LOCK));
    CHECK(stream_close(stream) == OK);

    CHECK(stream_open("/dev/mouse/events", OPEN_READ, &stream, 0) == OK);
    input_mouse_move(3, -2);
    READS("3 -2");
    input_mouse_button(1, true);
    input_mouse_wheel(-1);
    READS("l+");
    READS("w-");
    CHECK(driver_restart(&mouse_driver.common) == OK);
    READS("l-");
    input_mouse_move(-1, 0);
    READS("-1 0");
    CHECK(stream_close(stream) == OK);
    drivers_stop();
    test_end();
}
