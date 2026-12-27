// A keyboard and a mouse on the USB-A port, through a hub, also after unplugging them. It asks for
// one step at a time in the log, and goes on when it has seen it.
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "hid.h"
#include "keys.h"
#include "mouse.h"
#include "usb_port.h"

#define STEP_MS 60000
#define POLL_MS 100
#define SETTLE_US (1000 * 1000)     // a hub counts as empty when nothing new arrived for so long
#define BOTH_MS 10000               // step 7
#define BOTH_MIN_KEYS 5             // reports, in that time
#define BOTH_MIN_MOUSE 50
#define ROUNDS 3
#define RAW_LINES 5                 // of each kind, in each step: a mouse sends hundreds a second
#define MOVE_MIN 50                 // counts in one direction

#define KEY_A 0x04
#define KEY_D 0x07
#define KEY_S 0x16
#define KEY_Z 0x1D
#define KEY_ENTER 0x28
#define KEY_CAPS_LOCK 0x39
#define KEY_RIGHT 0x4F              // the arrows are together
#define KEY_UP 0x52
#define KEY_LEFT_SHIFT 0xE1
#define KEY_RIGHT_SHIFT 0xE5

#define BUTTON_LEFT 1
#define BUTTON_RIGHT 2

static const keys_layout_t boot_layout = {.report_id = 0, .first_key = 2, .key_count = 6};

// The two devices the steps ask for. A keyboard may also have a mouse's interface, and the other
// way round, so once the keyboard is known the mouse must be another product.
static hid_interface_t *keyboard, *mouse;
static uint32_t keyboard_product;

static keys_state_t keys;
static bool held[256];
static bool caps_lock;
static mouse_layout_t mouse_layout;
static bool mouse_known;            // its layout was understood
static uint32_t mouse_buttons;

// What the current step has seen.
static struct {
    int presses[256];
    int key_reports, mouse_reports, other_reports;
    int most_letters;               // of A, S and D, held at once
    int left, right, up, down;      // sums of the movement in each direction
    uint32_t buttons;
    bool wheel_up, wheel_down;
    int errors;
    int64_t empty_hub_since;
} seen;

static void begin_step(void)
{
    memset(&seen, 0, sizeof(seen));
}

static void print_ram(const char *when)
{
    printf("free internal RAM %s: %u bytes\n", when,
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
}

static void print_bytes(const char *what, const uint8_t *bytes, size_t length)
{
    printf("%s:", what);
    for (size_t i = 0; i < length; i++)
        printf(" %02x", bytes[i]);
    printf("\n");
}

static void on_key(keys_change_t change)
{
    printf("%s 0x%02x", change.pressed ? "pressed " : "released", change.key);
    if (change.key >= KEY_A && change.key <= KEY_Z)
        printf(" %c", 'A' + change.key - KEY_A);
    printf("\n");
    held[change.key] = change.pressed;
    if (!change.pressed)
        return;
    seen.presses[change.key]++;
    const int letters = held[KEY_A] + held[KEY_S] + held[KEY_D];
    if (letters > seen.most_letters)
        seen.most_letters = letters;
    if (change.key == KEY_CAPS_LOCK) {
        caps_lock = !caps_lock;
        hid_set_caps_light(keyboard, caps_lock);
    }
}

static void on_key_report(const hid_event_t *event)
{
    keys_change_t changes[KEYS_MAX_CHANGES];
    const int count = keys_read(&boot_layout, event->report, event->length, &keys, changes);
    seen.key_reports++;
    if (count < 0)
        print_bytes("keyboard report not understood", event->report, event->length);
    for (int i = 0; i < count; i++)
        on_key(changes[i]);
}

static void add_movement(const char *name, int distance, int *sum)
{
    if (distance <= 0)
        return;
    if (*sum < MOVE_MIN && *sum + distance >= MOVE_MIN)
        printf("moved %s\n", name);
    *sum += distance;
}

static void on_mouse_report(const hid_event_t *event)
{
    if (seen.mouse_reports++ < RAW_LINES)
        print_bytes("mouse report", event->report, event->length);
    mouse_report_t report;
    if (!mouse_known || !mouse_read(&mouse_layout, event->report, event->length, &report))
        return;
    add_movement("left", -report.x, &seen.left);
    add_movement("right", report.x, &seen.right);
    add_movement("up", -report.y, &seen.up);
    add_movement("down", report.y, &seen.down);
    if (report.buttons != mouse_buttons)
        printf("buttons: 0x%x\n", (unsigned)report.buttons);
    mouse_buttons = report.buttons;
    seen.buttons |= report.buttons;
    if (report.wheel)
        printf("wheel: %d\n", report.wheel);
    seen.wheel_up |= report.wheel > 0;
    seen.wheel_down |= report.wheel < 0;
}

static void print_field(const char *name, mouse_field_t field)
{
    printf(", %s %d bits at %d", name, field.bits, field.bit);
}

static void read_mouse_map(void)
{
    static uint32_t printed_product;
    size_t length;
    const uint8_t *map = hid_map(mouse, &length);
    mouse_known = map && mouse_find_layout(map, length, &mouse_layout);
    if (map && mouse->product != printed_product) {
        print_bytes("the mouse's description", map, length);
        printed_product = mouse->product;
    }
    if (!mouse_known) {
        printf("the mouse's description isn't understood: only raw bytes\n");
        return;
    }
    printf("mouse layout: report %d", mouse_layout.report_id);
    print_field("buttons", mouse_layout.buttons);
    print_field("x", mouse_layout.x);
    print_field("y", mouse_layout.y);
    print_field("wheel", mouse_layout.wheel);
    printf("\n");
}

static void on_found(hid_interface_t *interface)
{
    if (interface->kind == HID_KEYBOARD && !keyboard &&
        (keyboard_product == 0 || interface->product == keyboard_product)) {
        keyboard = interface;
        keyboard_product = interface->product;
        if (mouse && mouse->product == keyboard_product)
            mouse = NULL;
        hid_set_caps_light(keyboard, caps_lock);
    } else if (interface->kind == HID_MOUSE && !mouse && interface->product != keyboard_product) {
        mouse = interface;
        read_mouse_map();
    }
}

static void on_gone(const hid_interface_t *interface)
{
    if (interface == keyboard) {
        keyboard = NULL;
        memset(&keys, 0, sizeof(keys));
        memset(held, 0, sizeof(held));
    } else if (interface == mouse) {
        mouse = NULL;
        mouse_buttons = 0;
    }
}

static void on_event(const hid_event_t *event)
{
    switch (event->type) {
    case HID_FOUND:
        on_found(event->interface);
        break;
    case HID_GONE:
        on_gone(event->interface);
        break;
    case HID_ERROR:
        printf("transfer error: address %d, interface %d\n", event->interface->address,
               event->interface->number);
        seen.errors++;
        break;
    case HID_REPORT:
        if (event->interface == keyboard)
            on_key_report(event);
        else if (event->interface == mouse)
            on_mouse_report(event);
        else if (seen.other_reports++ < RAW_LINES)
            print_bytes("report of another interface", event->report, event->length);
        break;
    }
}

// Handles events until `done` (NULL: never) or the time limit. True if it was done.
static bool follow(int timeout_ms, bool (*done)(void))
{
    const int64_t deadline = esp_timer_get_time() + timeout_ms * 1000LL;
    while (!done || !done()) {
        if (esp_timer_get_time() >= deadline)
            return false;
        hid_event_t event;
        if (hid_wait(&event, POLL_MS))
            on_event(&event);
    }
    return true;
}

static bool wait_for(bool (*done)(void))
{
    const bool ok = follow(STEP_MS, done);
    if (ok)
        printf("ok\n");
    else
        printf("FAILED: not seen in %d s\n", STEP_MS / 1000);
    return ok;
}

static bool any_key(void)
{
    for (int key = 0; key < 256; key++)
        if (seen.presses[key])
            return true;
    return false;
}

static bool keyboard_there(void)
{
    return keyboard != NULL;
}

static bool keys_seen(void)
{
    int arrows = 0;
    for (int key = KEY_RIGHT; key <= KEY_UP; key++)
        arrows += seen.presses[key];
    return seen.presses[KEY_A] && seen.presses[KEY_ENTER] && arrows &&
           (seen.presses[KEY_LEFT_SHIFT] || seen.presses[KEY_RIGHT_SHIFT]) &&
           seen.presses[KEY_CAPS_LOCK] >= 2;
}

static bool three_at_once(void)
{
    return seen.most_letters == 3;
}

static bool empty_hub(void)
{
    if (keyboard || mouse || usb_port_hubs() == 0 || usb_port_hubs() != usb_port_devices()) {
        seen.empty_hub_since = 0;
        return false;
    }
    if (seen.empty_hub_since == 0)
        seen.empty_hub_since = esp_timer_get_time();
    return esp_timer_get_time() - seen.empty_hub_since >= SETTLE_US;
}

static bool both_on_hub(void)
{
    return keyboard && mouse && usb_port_hubs() > 0;
}

static bool mouse_tried(void)
{
    return seen.left >= MOVE_MIN && seen.right >= MOVE_MIN && seen.up >= MOVE_MIN &&
           seen.down >= MOVE_MIN && (seen.buttons & BUTTON_LEFT) && (seen.buttons & BUTTON_RIGHT) &&
           seen.wheel_up && seen.wheel_down;
}

static bool both_reported(void)
{
    return seen.key_reports && seen.mouse_reports;
}

static bool mouse_gone(void)
{
    return mouse == NULL;
}

static bool keyboard_gone(void)
{
    return keyboard == NULL;
}

static bool all_gone(void)
{
    return !keyboard && !mouse && usb_port_devices() == 0;
}

static bool try_keyboard(void)
{
    begin_step();
    printf("STEP 1: plug the keyboard straight into the USB-A port\n");
    if (!wait_for(keyboard_there))
        return false;
    begin_step();
    printf("STEP 2: press A, Shift, Enter and an arrow, in any order; then Caps Lock twice, "
           "watching its light\n");
    if (!wait_for(keys_seen) && !any_key())
        return false;
    return true;
}

static bool try_hub(void)
{
    begin_step();
    printf("STEP 4: take the keyboard out and plug in the hub, with nothing on it\n");
    bool ok = wait_for(empty_hub);
    begin_step();
    printf("STEP 5: plug the keyboard into the hub, then the mouse too\n");
    if (!wait_for(both_on_hub))
        return false;
    begin_step();
    printf("STEP 5: press a key\n");
    return wait_for(any_key) && ok;
}

static bool try_mouse(void)
{
    begin_step();
    printf("STEP 6: move the mouse left, right, up and down; press both buttons; turn the wheel "
           "both ways\n");
    return wait_for(mouse_tried);
}

static bool try_both(void)
{
    begin_step();
    printf("STEP 7: type while moving the mouse, without stopping, for %d s from the first key\n",
           BOTH_MS / 1000);
    if (!wait_for(both_reported))
        return false;
    begin_step();
    const int lost_before = hid_lost_reports();
    follow(BOTH_MS, NULL);
    const int lost = hid_lost_reports() - lost_before;
    const bool ok = seen.key_reports >= BOTH_MIN_KEYS && seen.mouse_reports >= BOTH_MIN_MOUSE &&
                    seen.errors == 0 && lost == 0;
    printf("%s: %d keyboard reports, %d mouse reports, %d transfer errors, %d reports lost\n",
           ok ? "ok" : "FAILED", seen.key_reports, seen.mouse_reports, seen.errors, lost);
    return ok;
}

static bool replug(int round, const char *what, bool (*gone)(void))
{
    begin_step();
    printf("STEP 8, round %d of %d: unplug the %s\n", round, ROUNDS, what);
    if (!wait_for(gone))
        return false;
    begin_step();
    printf("STEP 8, round %d of %d: plug the %s in again\n", round, ROUNDS, what);
    if (!wait_for(both_on_hub))
        return false;
    begin_step();
    printf("STEP 8, round %d of %d: press a key and move the mouse\n", round, ROUNDS);
    return wait_for(both_reported);
}

static bool try_unplugging(void)
{
    bool ok = true;
    print_ram("before unplugging");
    for (int round = 1; round <= ROUNDS; round++) {
        ok &= replug(round, "mouse", mouse_gone);
        ok &= replug(round, "keyboard", keyboard_gone);
        ok &= replug(round, "hub, with both on it,", all_gone);
    }
    print_ram("after unplugging");
    return ok;
}

static bool run(void)
{
    print_ram("before USB");
    if (!usb_port_start() || !hid_start())
        return false;
    print_ram("with USB started");
    if (!try_keyboard()) {
        printf("the keyboard alone doesn't work, so the hub isn't tried\n");
        return false;
    }
    bool ok = keys_seen();
    begin_step();
    printf("STEP 3: hold A, S and D together\n");
    ok &= wait_for(three_at_once);
    ok &= try_hub();
    if (!both_on_hub()) {
        printf("without both devices on the hub, the other steps make no sense\n");
        return false;
    }
    ok &= try_mouse();
    ok &= try_both();
    ok &= try_unplugging();
    return ok;
}

void app_main(void)
{
    const bool ok = run();
    printf("full-speed bit lost %d times\n", usb_port_bit_losses());
    printf("RESULT: %s\n", ok ? "ok" : "FAILED");
}
