/* Starting and stopping NimBLE, Espressif's Bluetooth LE library, whose controller is in the C6.
 * NimBLE calls us in a thread of its own, nimble_host, which must not wait: what it says goes into
 * a queue, for the thread bt. */
#include <stdatomic.h>
#include <string.h>

#include "bt.h"
#include "esp_err.h"
#include "esp_hosted_bt_host_stack.h"
#include "host/ble_hs.h"
#include "host/ble_store.h"
#include "host/util/util.h"
#include "log.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "platform.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#define STACK 4096
#define POLL_MS 10
#define STOP_LIMIT_US (5 * 1000 * 1000)
#define EVENTS 64
#define NOT_MEASURED 127 /* in place of a signal */
#define OUR_NAME "Two of Hearts"

/* Listening for 30 ms of every 300, in units of 0.625 ms: all the time, NimBLE's default, makes the
 * Wi-Fi's connection fall. */
#define LISTEN_EVERY 480
#define LISTEN_FOR 48

/* NimBLE has no header for it. */
void ble_store_config_init(void);

static Lock queue_lock; /* covers these five; the last one taken, and only for a moment */
static BtEvent queue[EVENTS];
static int first, count;
static unsigned lost;
static Thread *receiver; /* NULL: nobody wants the events */

static atomic_bool stopping; /* the thread bt-stop runs */
static uint8_t own_address_type; /* written before BT_READY, read after it */

/* ---- The queue ---- */

/* One place is only for BT_READY. */
static void post(const BtEvent *event)
{
    bool fits = true;

    lock(&queue_lock);
    if (receiver) {
        fits = count < (event->what == BT_HEARD ? EVENTS - 1 : EVENTS);
        if (fits)
            queue[(first + count++) % EVENTS] = *event;
        else if (event->what == BT_HEARD)
            lost++;
        thread_wake(receiver);
    }
    unlock(&queue_lock);
    if (!fits && event->what != BT_HEARD) {
        log_error("bt", "the queue of events is full");
        driver_ask_restart(&bt_driver.common);
    }
}

bool bt_nimble_event(BtEvent *event, unsigned *lost_now)
{
    lock(&queue_lock);
    bool found = count > 0;
    if (found) {
        *event = queue[first];
        first = (first + 1) % EVENTS;
        count--;
    }
    *lost_now = lost;
    unlock(&queue_lock);
    return found;
}

static void set_receiver(Thread *t)
{
    lock(&queue_lock);
    receiver = t;
    first = count = 0;
    unlock(&queue_lock);
}

/* ---- In the thread nimble_host ---- */

/* NimBLE has the address backwards. */
static BluetoothAddress convert_address(const ble_addr_t *from)
{
    BluetoothAddress to = { .random = from->type & 1 };

    for (size_t i = 0; i < sizeof to.bytes; i++)
        to.bytes[i] = from->val[sizeof to.bytes - 1 - i];
    return to;
}

static int gap_event(struct ble_gap_event *event, void *unused)
{
    (void)unused;
    if (event->type != BLE_GAP_EVENT_DISC)
        return 0;

    const struct ble_gap_disc_desc *heard = &event->disc;
    BtEvent e = { .what = BT_HEARD,
                  .piece = { .address = convert_address(&heard->addr),
                             .signal = heard->rssi == NOT_MEASURED ? 0 : heard->rssi,
                             .size = heard->length_data } };
    if (e.piece.size > BT_PIECE_MAX)
        e.piece.size = BT_PIECE_MAX;
    if (e.piece.size > 0)
        memcpy(e.piece.data, heard->data, e.piece.size);
    post(&e);
    return 0;
}

static void synced(void)
{
    int status = ble_hs_util_ensure_addr(0);
    if (status == 0)
        status = ble_hs_id_infer_auto(0, &own_address_type);
    post(&(BtEvent){ .what = BT_READY, .status = status });
}

static void lost_controller(int reason)
{
    log_error("bt", "NimBLE lost the C6: 0x%x", (unsigned)reason);
    driver_ask_restart(&bt_driver.common);
}

static void run_nimble(void *unused)
{
    (void)unused;
    nimble_port_run(); /* until nimble_port_stop */
    nimble_port_freertos_deinit();
}

/* ---- Start and stop, in the thread bt ---- */

static void configure(void)
{
    ble_hs_cfg.sync_cb = synced;
    ble_hs_cfg.reset_cb = lost_controller;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    /* We can show a number but not type one, so the keyboard types it. */
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_DISPLAY_ONLY;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_store_config_init(); /* in memory only (CONFIG_BT_NIMBLE_NVS_PERSIST) */
}

static bool start_host(void)
{
    esp_err_t e = nimble_port_init();
    if (e != ESP_OK) {
        log_error("bt", "nimble_port_init: %s", esp_err_to_name(e));
        return false;
    }
    configure();
    int status = ble_svc_gap_device_name_set(OUR_NAME);
    if (status != 0) {
        log_error("bt", "ble_svc_gap_device_name_set: 0x%x", (unsigned)status);
    } else {
        /* Not nimble_port_freertos_init, which crashes the kernel without memory. */
        e = esp_nimble_enable(run_nimble);
        if (e == ESP_OK)
            return true;
        log_error("bt", "esp_nimble_enable: %s", esp_err_to_name(e));
    }
    nimble_port_deinit();
    return false;
}

bool bt_nimble_start(void)
{
    esp_hosted_bt_host_stack_cfg_t stack = ESP_HOSTED_BT_HOST_STACK_CONFIG_DEFAULT();

    /* The limit counts only the pauses between the tries, and each try waits up to 5 s for the C6.
     * With the smallest one there are two. */
    stack.controller_ready_timeout_ms = 1;
    esp_err_t e = esp_hosted_bt_host_stack_setup(&stack);
    if (e != ESP_OK) {
        log_error("bt", "starting the C6's Bluetooth: %s", esp_err_to_name(e));
        return false;
    }
    set_receiver(thread_self());
    if (start_host())
        return true;
    set_receiver(NULL);
    esp_hosted_bt_host_stack_teardown();
    return false;
}

static void run_stop(void *unused)
{
    (void)unused;
    int status = nimble_port_stop();
    if (status != 0)
        log_error("bt", "nimble_port_stop: 0x%x", (unsigned)status);
    atomic_store(&stopping, false);
}

/* In a thread of its own, since nimble_port_stop may wait for ever. */
static bool stop_host(void)
{
    uint64_t start_us = time_now_us();

    atomic_store(&stopping, true);
    if (!thread_create("bt-stop", run_stop, NULL, STACK, PRIORITY_NORMAL)) {
        log_error("bt", "no memory for the thread that stops NimBLE");
        return false;
    }
    while (atomic_load(&stopping)) {
        if (time_now_us() - start_us > STOP_LIMIT_US)
            return false;
        thread_sleep(POLL_MS);
    }
    return true;
}

bool bt_nimble_stop(void)
{
    set_receiver(NULL);
    bool stopped = stop_host();
    if (stopped)
        nimble_port_deinit();
    else
        log_error("bt", "NimBLE didn't stop; only a restart of the computer helps");
    esp_hosted_bt_host_stack_teardown(); /* also if it didn't: the C6 then no longer reaches it */
    return stopped;
}

bool bt_nimble_search(bool on)
{
    /* Active: it also asks each peer for its second piece, often the one with the name. */
    const struct ble_gap_disc_params params = { .itvl = LISTEN_EVERY,
                                                .window = LISTEN_FOR,
                                                .passive = 0,
                                                .filter_duplicates = 0 };
    int status = on ? ble_gap_disc(own_address_type, BLE_HS_FOREVER, &params, gap_event, NULL)
                    : ble_gap_disc_cancel();

    if (status == 0 || (!on && status == BLE_HS_EALREADY))
        return true;
    log_error("bt", "%s a search: 0x%x", on ? "starting" : "ending", (unsigned)status);
    return false;
}

void bt_nimble_init(void)
{
    lock_init(&queue_lock);
}
