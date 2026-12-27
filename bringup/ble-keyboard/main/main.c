// Pairs a Bluetooth LE keyboard through the ESP32-C6, reads its keys, and checks that it comes back
// by itself: after being switched off, after a reset of the board, and after sleeping.
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "hid.h"
#include "keys.h"
#include "link.h"

#define ATTEMPTS 3
#define ROUNDS 3
#define STEP_MS 60000
#define SLEEP_MS (15 * 60 * 1000)
#define LOST_KEY_MS 5000            // for the key that woke the keyboard to arrive

#define KEY_A 0x04
#define KEY_B 0x05
#define KEY_C 0x06
#define KEY_D 0x07
#define KEY_S 0x16
#define KEY_Z 0x1D
#define KEY_ENTER 0x28
#define KEY_CAPS_LOCK 0x39
#define KEY_RIGHT 0x4F              // the arrows are together
#define KEY_UP 0x52
#define KEY_LEFT_SHIFT 0xE1
#define KEY_RIGHT_SHIFT 0xE5

typedef enum {
    STEP_DONE,
    STEP_TIMEOUT,
    STEP_DISCONNECTED,
    STEP_BROKEN,
} step_t;

static keys_layout_t layout;
static keys_state_t state;
static uint8_t lights;

// What the current step has seen.
static int presses[256];
static bool held[256];
static int press_count;
static int most_letters;            // of A, S and D, held at once
static int64_t first_press;
static int64_t last_report;

static int64_t now(void)
{
    return esp_timer_get_time();
}

static int ms_between(int64_t start, int64_t end)
{
    return (end - start) / 1000;
}

static void print_ram(const char *when)
{
    printf("free internal RAM %s: %u bytes\n", when,
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
}

static void begin_step(void)
{
    memset(presses, 0, sizeof(presses));
    press_count = 0;
    most_letters = 0;
}

static void forget_held_keys(void)
{
    memset(&state, 0, sizeof(state));
    memset(held, 0, sizeof(held));
}

static bool on_key(keys_change_t change, int64_t time)
{
    printf("%s 0x%02x", change.pressed ? "pressed " : "released", change.key);
    if (change.key >= KEY_A && change.key <= KEY_Z)
        printf(" %c", 'A' + change.key - KEY_A);
    printf("\n");
    held[change.key] = change.pressed;
    if (!change.pressed)
        return true;
    if (press_count++ == 0)
        first_press = time;
    presses[change.key]++;
    const int letters = held[KEY_A] + held[KEY_S] + held[KEY_D];
    if (letters > most_letters)
        most_letters = letters;
    if (change.key != KEY_CAPS_LOCK || !hid_has_lights(layout.report_id))
        return true;
    lights ^= HID_CAPS_LOCK;
    printf("Caps Lock light %s\n", lights & HID_CAPS_LOCK ? "on" : "off");
    return hid_set_lights(layout.report_id, lights);
}

static void print_raw(const hid_report_t *report, const link_event_t *event)
{
    if (report != NULL)
        printf("report %u:", report->id);
    else
        printf("notification of %u:", event->attribute);
    for (int i = 0; i < event->length && i < LINK_REPORT_MAX; i++)
        printf(" %02x", event->data[i]);
    printf("%s\n", event->length > LINK_REPORT_MAX ? " ..." : "");
}

static bool on_report(const link_event_t *event)
{
    last_report = event->time;
    const hid_report_t *report = hid_find(event->attribute);
    keys_change_t changes[KEYS_MAX_CHANGES];
    int count = -1;
    if (report != NULL && report->id == layout.report_id && event->length <= LINK_REPORT_MAX)
        count = keys_read(&layout, event->data, event->length, &state, changes);
    if (count < 0)
        print_raw(report, event);
    for (int i = 0; i < count; i++)
        if (!on_key(changes[i], event->time))
            return false;
    return true;
}

// Reads what the keyboard sends until `done` (NULL: never), a disconnection or the time limit.
static step_t follow(int timeout_ms, bool (*done)(void))
{
    const int64_t deadline = now() + timeout_ms * 1000LL;
    link_event_t event;
    while (done == NULL || !done()) {
        if (!link_wait(&event, deadline))
            return STEP_TIMEOUT;
        switch (event.type) {
        case LINK_REPORT:
            if (!on_report(&event))
                return STEP_BROKEN;
            break;
        case LINK_DISCONNECTED:
            printf("disconnected: %s (0x%x)\n", link_status_words(event.status), event.status);
            forget_held_keys();
            return STEP_DISCONNECTED;
        case LINK_SHOW_NUMBER:
        case LINK_PAIRED_AGAIN:
            printf("FAILED: the keyboard asks for a new pairing\n");
            return STEP_BROKEN;
        case LINK_ENCRYPTED:
            if (event.status == 0)
                break;
            printf("FAILED: the encryption ended: %s (0x%x)\n", link_status_words(event.status),
                   event.status);
            return STEP_BROKEN;
        default:
            break;
        }
    }
    return STEP_DONE;
}

static bool require(step_t result, step_t wanted)
{
    if (result == wanted)
        return true;
    if (result == STEP_TIMEOUT)
        printf("FAILED: not seen in %d s\n", STEP_MS / 1000);
    else if (result == STEP_DISCONNECTED)
        printf("FAILED: the keyboard left in the middle of the step\n");
    return false;
}

static bool read_keyboard(void)
{
    if (!hid_read())
        return false;
    size_t length;
    const uint8_t *map = hid_map(&length);
    if (!keys_find_layout(map, length, &layout)) {
        printf("FAILED: no report has the usual layout of a keyboard; raw bytes for %d s:\n",
               STEP_MS / 1000);
        // Too many keys for any report, so all are printed as they come.
        layout = (keys_layout_t){.key_count = UINT8_MAX};
        follow(STEP_MS, NULL);
        return false;
    }
    printf("keyboard: report %u, %u keys at once from byte %u, Caps Lock light: %s\n",
           layout.report_id, layout.key_count, layout.first_key,
           hid_has_lights(layout.report_id) ? "yes" : "none");
    return true;
}

static bool pair(link_keyboard_t *keyboard)
{
    bool number = true;
    for (int attempt = 1; attempt <= ATTEMPTS; attempt++) {
        printf("STEP 1: put the keyboard in pairing mode; if a number appears here, type it "
               "and Enter within 30 s (attempt %d of %d)\n", attempt, ATTEMPTS);
        if (!link_search(keyboard))
            return false;
        link_pairing_t result = link_pair(keyboard, number);
        if (result == LINK_PAIRING_REFUSED && number) {
            printf("trying once more without asking for a number\n");
            number = false;
            result = link_pair(keyboard, number);
        }
        if (result == LINK_PAIRED)
            return true;
        if (result == LINK_BROKEN)
            return false;
    }
    printf("FAILED: not paired in %d attempts\n", ATTEMPTS);
    return false;
}

static bool all_keys_seen(void)
{
    int arrows = 0;
    for (int key = KEY_RIGHT; key <= KEY_UP; key++)
        arrows += presses[key];
    return presses[KEY_A] && (presses[KEY_LEFT_SHIFT] || presses[KEY_RIGHT_SHIFT]) &&
           presses[KEY_ENTER] && arrows && presses[KEY_CAPS_LOCK] >= 2;
}

static bool three_at_once(void)
{
    return most_letters == 3;
}

static bool any_key(void)
{
    return press_count > 0;
}

static bool c_pressed(void)
{
    return presses[KEY_C] > 0;
}

static bool try_keys(void)
{
    begin_step();
    printf("STEP 2: press A, Shift, Enter and an arrow, in any order; then Caps Lock twice\n");
    if (!require(follow(STEP_MS, all_keys_seen), STEP_DONE))
        return false;
    begin_step();
    printf("STEP 3: hold A, S and D together\n");
    return require(follow(STEP_MS, three_at_once), STEP_DONE);
}

// Waits for the keyboard to connect by itself.
static bool come_back(const link_keyboard_t *keyboard, int64_t *connected_at)
{
    const link_return_t result = link_await(keyboard, STEP_MS, connected_at);
    if (result == LINK_NOT_BACK)
        printf("FAILED: the keyboard didn't connect in %d s\n", STEP_MS / 1000);
    return result == LINK_BACK;
}

static bool switch_off_and_on(const link_keyboard_t *keyboard, int round)
{
    printf("STEP 4, %d of %d: switch the keyboard OFF\n", round, ROUNDS);
    if (!require(follow(STEP_MS, NULL), STEP_DISCONNECTED))
        return false;
    begin_step();
    printf("STEP 4, %d of %d: switch it ON and press a key\n", round, ROUNDS);
    int64_t connected_at;
    if (!come_back(keyboard, &connected_at) || !require(follow(STEP_MS, any_key), STEP_DONE))
        return false;
    printf("back, with no pairing; first key %d ms after the connection\n",
           ms_between(connected_at, first_press));
    return true;
}

static bool first_half(void)
{
    link_keyboard_t keyboard;
    print_ram("before Bluetooth");
    if (!link_start() || !link_forget_all() || !pair(&keyboard) || !read_keyboard())
        return false;
    print_ram("connected");
    if (!try_keys())
        return false;
    for (int round = 1; round <= ROUNDS; round++)
        if (!switch_off_and_on(&keyboard, round))
            return false;
    print_ram("after step 4");
    return link_same_keys(&keyboard);
}

static bool return_after_reset(link_keyboard_t *keyboard)
{
    begin_step();
    printf("STEP 5: the board was reset; press a key, more than once if nothing happens\n");
    print_ram("before Bluetooth");
    int64_t connected_at;
    if (!link_start() || !link_paired_keyboard(keyboard) || !come_back(keyboard, &connected_at))
        return false;
    // The log's clock counts from the reset, the other from the start of this program.
    printf("back, with no pairing, %d ms after the reset\n",
           (int)esp_log_timestamp() - ms_between(connected_at, now()));
    if (!read_keyboard())
        return false;
    printf("STEP 5: press a key\n");
    return require(follow(STEP_MS, any_key), STEP_DONE);
}

// Only reports, but for a new pairing, a failed encryption or a fault on our side.
static bool sleep_and_wake(const link_keyboard_t *keyboard)
{
    printf("STEP 6: leave the keyboard alone until it sleeps, %d min at most\n", SLEEP_MS / 60000);
    last_report = now();
    step_t result = follow(SLEEP_MS, NULL);
    if (result == STEP_TIMEOUT) {
        printf("it never disconnected\n");
        return true;
    }
    if (result != STEP_DISCONNECTED)
        return false;
    printf("it slept %d s after its last key\n", ms_between(last_report, now()) / 1000);

    begin_step();
    const int64_t asked_at = now();
    int64_t connected_at;
    printf("STEP 6: press B, once\n");
    const link_return_t back = link_await(keyboard, STEP_MS, &connected_at);
    if (back == LINK_NOT_BACK)
        printf("it didn't come back in %d s\n", STEP_MS / 1000);
    if (back != LINK_BACK)
        return back == LINK_NOT_BACK;
    printf("back %d ms after the request to press B\n", ms_between(asked_at, connected_at));
    result = follow(LOST_KEY_MS, any_key);
    if (result == STEP_DONE)
        printf("first key %d ms after the connection\n", ms_between(connected_at, first_press));
    if (result == STEP_DONE || result == STEP_TIMEOUT) {
        printf("STEP 6: press C\n");
        result = follow(STEP_MS, c_pressed);
    }
    printf("B %s; C %s\n", presses[KEY_B] ? "arrived" : "was LOST",
           presses[KEY_C] ? "arrived" : "was LOST");
    return result != STEP_BROKEN;
}

static bool second_half(void)
{
    link_keyboard_t keyboard;
    if (!return_after_reset(&keyboard) || !sleep_and_wake(&keyboard))
        return false;
    print_ram("after step 6");
    return link_same_keys(&keyboard);
}

void app_main(void)
{
    const esp_reset_reason_t reason = esp_reset_reason();
    if (reason == ESP_RST_PANIC || reason == ESP_RST_INT_WDT || reason == ESP_RST_TASK_WDT ||
        reason == ESP_RST_WDT) {
        printf("FAILED: the board crashed, reset reason %d\n", reason);
        printf("RESULT: failed\n");
        return;
    }
    // Our own restart, between the halves, is the only one of this kind.
    if (reason != ESP_RST_SW) {
        if (first_half()) {
            printf("resetting the board, for step 5\n");
            fflush(stdout);
            esp_restart();
        }
        printf("RESULT: failed\n");
        return;
    }
    printf("RESULT: %s\n", second_half() ? "ok" : "failed");
}
