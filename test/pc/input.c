/* The emulator's keyboard and mouse drivers, through their headers. */
#include "input-events.h"
#include "kernel.h"
#include "pc.h"

static void test_keys(void)
{
    input_key(4, true);
    input_key(4, true); /* no change */
    input_key(4, false);
    input_key(4, false);
    input_key(5, false);
    CHECK_EVENTS("key 4 down\nkey 4 up\n");

    input_key(0, true);
    input_key(3, true);
    input_key(232, true);
    input_key(100000, true);
    CHECK_EVENTS("");
    input_key(231, true);
    input_key(231, false);
    CHECK_EVENTS("key 231 down\nkey 231 up\n");
}

static void test_mouse(void)
{
    input_mouse_move(3, -2);
    input_mouse_move(0, 0);
    input_mouse_button(1, true);
    input_mouse_button(1, true);
    input_mouse_button(1, false);
    input_mouse_button(2, false);
    input_mouse_button(0, true);
    input_mouse_button(33, true);
    input_mouse_wheel(-1);
    input_mouse_wheel(0);
    CHECK_EVENTS("move 3 -2\nbutton 1 down\nbutton 1 up\nwheel -1\n");
}

static void test_release_all(void)
{
    input_key(225, true);
    input_key(4, true);
    input_mouse_button(3, true);
    CHECK_EVENTS("key 225 down\nkey 4 down\nbutton 3 down\n");
    input_release_all();
    CHECK_EVENTS("key 4 up\nkey 225 up\nbutton 3 up\n");
    input_release_all();
    CHECK_EVENTS("");
}

static void test_lights(void)
{
    CHECK(input_lights() == 0);
    CHECK(keyboard_set_lights(keyboard, LIGHT_CAPS_LOCK | LIGHT_NUM_LOCK) == OK);
    CHECK(input_lights() == (LIGHT_CAPS_LOCK | LIGHT_NUM_LOCK));
    CHECK(keyboard_set_lights(keyboard, 8) == ERROR_BAD_REQUEST);
    CHECK(input_lights() == (LIGHT_CAPS_LOCK | LIGHT_NUM_LOCK));
}

/* A new keyboard has nothing held and no lights. */
static void test_restart(void)
{
    input_key(4, true);
    input_mouse_button(1, true);
    CHECK_EVENTS("key 4 down\nbutton 1 down\n");
    CHECK(driver_restart(&keyboard_driver.common) == OK);
    CHECK(driver_restart(&mouse_driver.common) == OK);
    CHECK(input_lights() == 0);
    input_key(4, false);
    input_mouse_button(1, false);
    CHECK_EVENTS("");
    input_key(4, true);
    input_key(4, false);
    CHECK_EVENTS("key 4 down\nkey 4 up\n");
}

static atomic_bool typing;
static Thread *main_thread;

static void type(void *arg)
{
    (void)arg;
    while (atomic_load(&typing)) {
        input_key(4, true);
        input_mouse_move(1, 1);
        input_release_all();
        lock(&events_lock);
        events_text[0] = '\0';
        unlock(&events_lock);
    }
    thread_wake(main_thread);
}

static void test_restart_while_typing(void)
{
    main_thread = thread_self();
    atomic_store(&typing, true);
    CHECK(thread_create("type", type, NULL, 4096, PRIORITY_NORMAL));
    for (int i = 0; i < 50; i++)
        CHECK(driver_restart(&keyboard_driver.common) == OK &&
              driver_restart(&mouse_driver.common) == OK);
    atomic_store(&typing, false);
    thread_sleep(FOREVER);
}

static void test_paired(void)
{
    input_paired_key(4, true); /* not connected */
    input_paired_mouse_move(1, 1);
    CHECK_EVENTS("");
    CHECK(!is_there(&paired_keyboard) && !is_there(&paired_mouse));

    input_connect_paired_keyboard(true);
    input_connect_paired_keyboard(true);
    input_connect_paired_mouse(true);
    CHECK(is_there(&paired_keyboard) && is_there(&paired_mouse));
    CHECK(strcmp(paired_keyboard->name, "Test keyboard") == 0);
    CHECK(strcmp(paired_mouse->name, "Test mouse") == 0);

    /* The same key on both, each with its own state. */
    input_key(4, true);
    input_paired_key(4, true);
    input_paired_key(4, false);
    input_release_all();
    input_paired_mouse_move(2, 3);
    CHECK_EVENTS("key 4 down\npaired key 4 down\npaired key 4 up\nkey 4 up\npaired move 2 3\n");

    CHECK(keyboard_set_lights(keyboard, LIGHT_NUM_LOCK) == OK);
    CHECK(keyboard_set_lights(paired_keyboard, LIGHT_CAPS_LOCK) == OK);
    CHECK(input_lights() == LIGHT_NUM_LOCK);

    input_paired_key(5, true);
    CHECK_EVENTS("paired key 5 down\n");
    input_release_all(); /* only the PC's */
    CHECK_EVENTS("");
    input_connect_paired_keyboard(false);
    input_connect_paired_keyboard(false);
    input_connect_paired_mouse(false);
    CHECK(!is_there(&paired_keyboard) && !is_there(&paired_mouse) && keyboard && mouse);
    input_paired_key(5, false);
    CHECK_EVENTS("");

    /* A restart brings both back, with nothing held. */
    input_connect_paired_keyboard(true);
    input_paired_key(5, true);
    CHECK_EVENTS("paired key 5 down\n");
    CHECK(driver_restart(&keyboard_driver.common) == OK);
    CHECK(keyboard && is_there(&paired_keyboard));
    input_paired_key(5, false);
    input_paired_key(6, true);
    input_key(6, true);
    input_release_all();
    CHECK_EVENTS("paired key 6 down\nkey 6 down\nkey 6 up\n");
    input_connect_paired_keyboard(false);
}

static atomic_bool connecting;

static void connect_and_disconnect(void *arg)
{
    (void)arg;
    for (int i = 0; i < 200; i++) {
        input_connect_paired_keyboard(i % 2 == 0);
        input_connect_paired_mouse(i % 2 == 0);
        input_paired_key(4, true);
        input_paired_mouse_move(1, 1);
    }
    atomic_store(&connecting, false);
    thread_wake(main_thread);
}

static void test_restart_while_connecting(void)
{
    atomic_store(&connecting, true);
    CHECK(thread_create("connect", connect_and_disconnect, NULL, 8192, PRIORITY_NORMAL));
    while (atomic_load(&connecting))
        CHECK(driver_restart(&keyboard_driver.common) == OK &&
              driver_restart(&mouse_driver.common) == OK);
    CHECK(!is_there(&paired_keyboard) && !is_there(&paired_mouse) && keyboard && mouse);
    lock(&events_lock);
    events_text[0] = '\0';
    unlock(&events_lock);
}

static void test_stopped(void)
{
    drivers_stop();
    input_key(4, true);
    input_mouse_button(1, true);
    input_mouse_move(1, 1);
    input_mouse_wheel(1);
    input_release_all();
    CHECK_EVENTS("");
}

void kernel_main(void)
{
    input_key(4, true); /* before the start */
    input_events_start();
    CHECK_EVENTS("");
    test_keys();
    test_mouse();
    test_release_all();
    test_lights();
    test_restart();
    test_restart_while_typing();
    test_paired();
    test_restart_while_connecting();
    test_stopped();
    test_end();
}
