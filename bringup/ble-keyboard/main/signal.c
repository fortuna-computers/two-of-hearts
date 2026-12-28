// The mode "signal" (make flash T=ble-keyboard MODE=signal): searches for ever and prints, each
// second, how strongly the RK302 in pairing mode is heard. It connects to nothing.
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "link.h"

#define KEYBOARD_NAME "Bluetooth Keyboard"      // what the RK302 calls itself
#define NOT_MEASURED 127
// It takes a new address each time it enters pairing mode: the oldest is forgotten.
#define MAX_ADDRESSES 8

typedef struct {
    int count, sum, weakest, strongest;
} signal_t;

static const signal_t nothing = {.weakest = INT_MAX, .strongest = INT_MIN};

// Only for NimBLE's task.
static ble_addr_t addresses[MAX_ADDRESSES];
static int address_count;

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static signal_t heard;
static int others;                              // advertisements of all other devices

static bool is_known(const ble_addr_t *address)
{
    for (int i = 0; i < MIN(address_count, MAX_ADDRESSES); i++)
        if (ble_addr_cmp(&addresses[i], address) == 0)
            return true;
    return false;
}

static bool tells_name(const struct ble_gap_disc_desc *advertisement)
{
    struct ble_hs_adv_fields fields;
    return ble_hs_adv_parse_fields(&fields, advertisement->data, advertisement->length_data) == 0 &&
           fields.name != NULL && fields.name_len == strlen(KEYBOARD_NAME) &&
           memcmp(fields.name, KEYBOARD_NAME, fields.name_len) == 0;
}

// The name comes in only one of the two pieces a device sends, so the address stands for it.
static bool is_keyboard(const struct ble_gap_disc_desc *advertisement)
{
    if (is_known(&advertisement->addr))
        return true;
    if (!tells_name(advertisement))
        return false;
    addresses[address_count++ % MAX_ADDRESSES] = advertisement->addr;
    return true;
}

static int on_gap_event(struct ble_gap_event *event, void *arg)
{
    if (event->type != BLE_GAP_EVENT_DISC || event->disc.rssi == NOT_MEASURED)
        return 0;
    const int signal = event->disc.rssi;
    const bool keyboard = is_keyboard(&event->disc);
    taskENTER_CRITICAL(&lock);
    if (keyboard) {
        heard.count++;
        heard.sum += signal;
        heard.weakest = MIN(heard.weakest, signal);
        heard.strongest = MAX(heard.strongest, signal);
    } else {
        others++;
    }
    taskEXIT_CRITICAL(&lock);
    return 0;
}

static bool start_search(void)
{
    // As in link_search().
    const struct ble_gap_disc_params params = {.passive = 0, .filter_duplicates = 0};
    uint8_t own_address_type;
    int status = ble_hs_id_infer_auto(0, &own_address_type);
    if (status == 0)
        status = ble_gap_disc(own_address_type, BLE_HS_FOREVER, &params, on_gap_event, NULL);
    if (status != 0)
        printf("FAILED: searching: %s (0x%x)\n", link_status_words(status), status);
    return status == 0;
}

void app_main(void)
{
    heard = nothing;
    if (!link_start() || !start_search()) {
        printf("RESULT: failed\n");
        return;
    }
    printf("STEP: put the keyboard in pairing mode\n");
    TickType_t last = xTaskGetTickCount();
    while (true) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(1000));
        taskENTER_CRITICAL(&lock);
        const signal_t second = heard;
        const int other_devices = others;
        heard = nothing;
        others = 0;
        taskEXIT_CRITICAL(&lock);
        if (second.count == 0)
            printf("SIGNAL none (others %d)\n", other_devices);
        else
            printf("SIGNAL average %.1f weakest %d strongest %d count %d (others %d)\n",
                   (double)second.sum / second.count, second.weakest, second.strongest,
                   second.count, other_devices);
    }
}
