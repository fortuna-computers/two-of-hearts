#include "keyboard.h"

#include <inttypes.h>
#include <stdio.h>

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "hid.h"
#include "host/ble_hs.h"
#include "host/ble_store.h"
#include "host/util/util.h"
#include "keys.h"
#include "link.h"

#define RETURN_MS 60000
#define ROUNDS 4
#define ASK_EVERY_US 100000
#define DEVICE_NAME 0x2A00
// NimBLE itself gives up after 30 s and then always answers.
#define ANSWER_TIMEOUT_MS 35000

static link_keyboard_t keyboard;
static keys_layout_t layout;
static keys_state_t state;
static uint16_t name_attribute;

static SemaphoreHandle_t answered;
static int answer_status;

// Written by the main and NimBLE's tasks, read by the one that measures.
static portMUX_TYPE stats_lock = portMUX_INITIALIZER_UNLOCKED;
static keyboard_stats_t stats;
static bool searching;

static int on_name_found(uint16_t connection, const struct ble_gatt_error *error,
                         struct ble_gatt_attr *attribute, void *arg)
{
    if (error->status == 0) {
        name_attribute = attribute->handle;
        return 0;
    }
    answer_status = error->status == BLE_HS_EDONE ? 0 : error->status;
    xSemaphoreGive(answered);
    return 0;
}

static int on_name(uint16_t connection, const struct ble_gatt_error *error,
                   struct ble_gatt_attr *attribute, void *arg)
{
    answer_status = error->status;
    xSemaphoreGive(answered);
    return 0;
}

static int wait_answer(int status)
{
    if (status != 0)
        return status;
    if (xSemaphoreTake(answered, pdMS_TO_TICKS(ANSWER_TIMEOUT_MS)) != pdTRUE)
        abort();
    return answer_status;
}

static bool find_name(void)
{
    const int status = wait_answer(ble_gattc_read_by_uuid(
        link_connection(), 1, UINT16_MAX, BLE_UUID16_DECLARE(DEVICE_NAME), on_name_found, NULL));
    if (status == 0 && name_attribute != 0)
        return true;
    printf("FAILED: finding the keyboard's name: %s (0x%x)\n", link_status_words(status), status);
    return false;
}

static void ask_name(void)
{
    const int64_t start = esp_timer_get_time();
    const int status = wait_answer(ble_gattc_read(link_connection(), name_attribute, on_name, NULL));
    const int64_t took = esp_timer_get_time() - start;
    taskENTER_CRITICAL(&stats_lock);
    if (status != 0) {
        stats.failures++;
    } else {
        stats.answers++;
        stats.total_us += took;
        stats.worst_us = MAX(stats.worst_us, took);
    }
    taskEXIT_CRITICAL(&stats_lock);
}

static bool paired_before(void)
{
    ble_addr_t addresses[MYNEWT_VAL(BLE_STORE_MAX_BONDS)];
    int count = 0;
    return ble_store_util_bonded_peers(addresses, &count, MYNEWT_VAL(BLE_STORE_MAX_BONDS)) == 0 &&
           count == 1;
}

static bool take_paired(void)
{
    if (!paired_before() || !link_paired_keyboard(&keyboard))
        return false;
    printf("STEP: press a key on the paired keyboard\n");
    int64_t connected_at;
    return link_await(&keyboard, RETURN_MS, &connected_at) == LINK_BACK;
}

static bool pair_new(void)
{
    printf("STEP: put a keyboard in pairing mode\n");
    link_keyboard_t found;
    if (!link_search(&found) || !link_forget_all() || link_pair(&found, true) != LINK_PAIRED)
        return false;
    keyboard = found;
    return true;
}

static bool read_layout(void)
{
    size_t length;
    const uint8_t *map = hid_map(&length);
    if (keys_find_layout(map, length, &layout))
        return true;
    printf("FAILED: no report has the usual layout of a keyboard\n");
    return false;
}

bool keyboard_connect(void)
{
    answered = xSemaphoreCreateBinary();
    if (answered == NULL) {
        printf("FAILED: no memory for the keyboard's answers\n");
        return false;
    }
    for (int round = 0; round < ROUNDS; round++)
        if (take_paired() || pair_new())
            return hid_read() && read_layout() && find_name();
    return false;
}

static void on_report(const link_event_t *event)
{
    const hid_report_t *report = hid_find(event->attribute);
    keys_change_t changes[KEYS_MAX_CHANGES];
    if (report == NULL || report->id != layout.report_id || event->length > LINK_REPORT_MAX)
        return;
    const int count = keys_read(&layout, event->data, event->length, &state, changes);
    int pressed = 0;
    for (int i = 0; i < count; i++)
        pressed += changes[i].pressed;
    taskENTER_CRITICAL(&stats_lock);
    stats.pressed += pressed;
    taskEXIT_CRITICAL(&stats_lock);
}

static void come_back(void)
{
    printf("LOST the keyboard; waiting for it\n");
    state = (keys_state_t){0};
    taskENTER_CRITICAL(&stats_lock);
    stats.losses++;
    stats.connected = false;
    taskEXIT_CRITICAL(&stats_lock);
    int64_t connected_at;
    while (link_await(&keyboard, RETURN_MS, &connected_at) != LINK_BACK)
        link_disconnect();
    printf("the keyboard is back\n");
    taskENTER_CRITICAL(&stats_lock);
    stats.connected = true;
    taskEXIT_CRITICAL(&stats_lock);
}

void keyboard_follow(void)
{
    taskENTER_CRITICAL(&stats_lock);
    stats.connected = true;
    taskEXIT_CRITICAL(&stats_lock);
    int64_t next = esp_timer_get_time();
    while (true) {
        link_event_t event;
        if (!link_wait(&event, next)) {
            ask_name();
            next = MAX(next + ASK_EVERY_US, esp_timer_get_time());
        } else if (event.type == LINK_REPORT) {
            on_report(&event);
        } else if (event.type == LINK_DISCONNECTED) {
            printf("disconnected: %s (0x%x)\n", link_status_words(event.status), event.status);
            come_back();
        }
    }
}

static int on_heard(struct ble_gap_event *event, void *arg)
{
    if (event->type == BLE_GAP_EVENT_DISC) {
        taskENTER_CRITICAL(&stats_lock);
        stats.heard++;
        taskEXIT_CRITICAL(&stats_lock);
    }
    return 0;
}

static bool start_search(void)
{
    // As in link_search().
    const struct ble_gap_disc_params params = {.passive = 0, .filter_duplicates = 0};
    uint8_t own_address_type;
    int status = ble_hs_id_infer_auto(0, &own_address_type);
    if (status == 0)
        status = ble_gap_disc(own_address_type, BLE_HS_FOREVER, &params, on_heard, NULL);
    if (status != 0)
        printf("FAILED: searching: %s (0x%x)\n", link_status_words(status), status);
    return status == 0;
}

bool keyboard_begin_measure(bool search)
{
    taskENTER_CRITICAL(&stats_lock);
    stats = (keyboard_stats_t){.connected = stats.connected};
    taskEXIT_CRITICAL(&stats_lock);
    searching = search && start_search();
    return searching == search;
}

keyboard_stats_t keyboard_end_measure(void)
{
    if (searching)
        ble_gap_disc_cancel();
    searching = false;
    taskENTER_CRITICAL(&stats_lock);
    const keyboard_stats_t copy = stats;
    taskEXIT_CRITICAL(&stats_lock);
    return copy;
}

bool keyboard_report(const keyboard_stats_t *stats)
{
    printf("keyboard: %s, lost %d times; %d answers, %d failed, %.1f ms on average, %.1f at worst; "
           "%d keys pressed; %d advertisements heard\n",
           stats->connected ? "connected" : "NOT connected", stats->losses, stats->answers,
           stats->failures, stats->answers > 0 ? stats->total_us / 1000.0 / stats->answers : 0,
           stats->worst_us / 1000.0, stats->pressed, stats->heard);
    const bool ok = stats->connected && stats->losses == 0 && stats->failures == 0 &&
                    stats->answers > 0;
    if (!ok)
        printf("FAILED: the keyboard was not there all the time\n");
    return ok;
}
