#include "link.h"

#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "eh_common_fw_version.h"
#include "eh_host_core.h"
#include "eh_host_feat_system.h"
#include "eh_host_mcu_transport_init_event.h"
#include "esp_err.h"
#include "esp_event.h"
#include "esp_hosted_bt_host_stack.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "host/ble_store.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "nvs_flash.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

// What the C6 must run (2.4b1).
#define C6_VERSION EH_VERSION_VAL(3, 1, 0)

#define APPEARANCE_KEYBOARD 0x03C1
#define SERVICE_HID 0x1812

#define READY_TIMEOUT_MS 10000
#define SEARCH_TIMEOUT_MS 60000
#define SEARCH_MORE_MS 10000        // from the first keyboard on, for a stronger one
#define CONNECT_TIMEOUT_MS 10000
#define PAIR_TIMEOUT_MS 40000       // NimBLE itself gives up after 30 s without an answer
#define DISCONNECT_TIMEOUT_MS 5000
#define SILENCE_TIMEOUT_MS 6000     // of a connection; with room for 20 skipped turns

#define MAX_FOUND 64
#define MAX_EVENTS 64

// A device silent for so long at the end of a search is gone. The RK302 takes a new address when it
// enters pairing mode, and the old one falls silent.
#define SILENT_MS 3000

// NimBLE has no header for it.
void ble_store_config_init(void);

typedef struct {
    link_keyboard_t keyboard;
    uint16_t appearance;
    bool hid;
    bool discoverable;              // in pairing mode
    int8_t strongest;
    int64_t last_heard;
} found_t;

static QueueHandle_t events;
static uint8_t own_address_type;
static uint16_t connection = BLE_HS_CONN_HANDLE_NONE;
static atomic_bool own_interval;        // set by us, so the keyboard may not change it

// Those of the first pairing, or those found after a reset.
static struct ble_store_value_sec first_keys;

// Filled by NimBLE's task during a search.
static portMUX_TYPE found_lock = portMUX_INITIALIZER_UNLOCKED;
static found_t found[MAX_FOUND];
static int found_count;
static bool keyboard_seen;

static int ms_since(int64_t start)
{
    return (esp_timer_get_time() - start) / 1000;
}

static bool ok(const char *call, esp_err_t err)
{
    if (err != ESP_OK)
        printf("FAILED: %s: %s (0x%x)\n", call, esp_err_to_name(err), err);
    return err == ESP_OK;
}

const char *link_status_words(int status)
{
    switch (status) {
    case BLE_HS_ENOTCONN: return "the connection fell";
    case BLE_HS_ETIMEOUT: return "no answer in time";
    case BLE_HS_SM_US_ERR(BLE_SM_ERR_CONFIRM_MISMATCH):
    case BLE_HS_SM_PEER_ERR(BLE_SM_ERR_CONFIRM_MISMATCH):
    case BLE_HS_SM_PEER_ERR(BLE_SM_ERR_PASSKEY): return "the number typed was wrong";
    case BLE_HS_SM_US_ERR(BLE_SM_ERR_AUTHREQ):
    case BLE_HS_SM_PEER_ERR(BLE_SM_ERR_AUTHREQ): return "the terms of the pairing were refused";
    case BLE_HS_SM_PEER_ERR(BLE_SM_ERR_PAIR_NOT_SUPP): return "the keyboard doesn't pair now";
    case BLE_HS_HCI_ERR(BLE_ERR_PINKEY_MISSING): return "the keyboard has lost its key";
    case BLE_HS_HCI_ERR(BLE_ERR_CONN_SPVN_TMO): return "the keyboard is no longer heard";
    case BLE_HS_HCI_ERR(BLE_ERR_REM_USER_CONN_TERM): return "closed by the keyboard";
    case BLE_HS_HCI_ERR(BLE_ERR_CONN_TERM_LOCAL): return "closed by us";
    case BLE_ERR_CONN_ESTABLISHMENT:
    case BLE_HS_HCI_ERR(BLE_ERR_CONN_ESTABLISHMENT): return "the connection didn't hold";
    default: return "see ble_hs.h";
    }
}

static bool nimble_ok(const char *call, int status)
{
    if (status != 0)
        printf("FAILED: %s: %s (0x%x)\n", call, link_status_words(status), status);
    return status == 0;
}

static void post_event(const link_event_t *event)
{
    // The main task always empties the queue: a full one is a fault of this program.
    if (xQueueSend(events, event, 0) != pdTRUE)
        abort();
}

static void post(link_event_type_t type, int status, uint16_t handle)
{
    const link_event_t event = {.type = type, .status = status, .connection = handle,
                                .time = esp_timer_get_time()};
    post_event(&event);
}

static void post_report(const struct os_mbuf *data, uint16_t attribute, uint16_t handle)
{
    link_event_t event = {.type = LINK_REPORT, .connection = handle, .attribute = attribute,
                          .time = esp_timer_get_time(), .length = OS_MBUF_PKTLEN(data)};
    os_mbuf_copydata(data, 0, MIN(event.length, LINK_REPORT_MAX), event.data);
    post_event(&event);
}

bool link_wait(link_event_t *event, int64_t deadline)
{
    const int64_t left = deadline - esp_timer_get_time();
    if (xQueueReceive(events, event, left > 0 ? pdMS_TO_TICKS(left / 1000) : 0) != pdTRUE)
        return false;
    if (event->type == LINK_DISCONNECTED)
        connection = BLE_HS_CONN_HANDLE_NONE;
    return true;
}

uint16_t link_connection(void)
{
    return connection;
}

bool link_ask_interval(int interval_us, int skips)
{
    const uint16_t interval = interval_us / 1250;
    const struct ble_gap_upd_params params = {
        .itvl_min = interval, .itvl_max = interval, .latency = skips,
        .supervision_timeout = SILENCE_TIMEOUT_MS / 10};
    own_interval = true;
    return nimble_ok("asking for another interval", ble_gap_update_params(connection, &params));
}

void link_print_interval(void)
{
    struct ble_gap_conn_desc description;
    if (nimble_ok("reading the connection", ble_gap_conn_find(connection, &description)))
        printf("connection: every %.2f ms, the keyboard may skip %u, given up after %d ms\n",
               description.conn_itvl * 1.25, description.conn_latency,
               description.supervision_timeout * 10);
}

// Waits for one type of event and drops the others.
static bool wait_for(link_event_type_t type, int timeout_ms, link_event_t *event)
{
    const int64_t deadline = esp_timer_get_time() + timeout_ms * 1000LL;
    while (link_wait(event, deadline))
        if (event->type == type)
            return true;
    return false;
}

static bool is_keyboard(const found_t *device)
{
    return device->appearance == APPEARANCE_KEYBOARD || device->hid;
}

static found_t *find_or_add(const ble_addr_t *address)
{
    for (int i = 0; i < found_count; i++)
        if (ble_addr_cmp(&found[i].keyboard.address, address) == 0)
            return &found[i];
    if (found_count == MAX_FOUND)
        return NULL;
    found_t *device = &found[found_count++];
    *device = (found_t){.keyboard.address = *address, .strongest = INT8_MIN};
    return device;
}

static void add_fields(found_t *device, const struct ble_hs_adv_fields *fields)
{
    if (fields->name != NULL && fields->name_len > 0) {
        const size_t length = MIN(fields->name_len, sizeof(device->keyboard.name) - 1);
        memcpy(device->keyboard.name, fields->name, length);
        device->keyboard.name[length] = '\0';
    }
    if (fields->appearance_is_present)
        device->appearance = fields->appearance;
    for (int i = 0; i < fields->num_uuids16; i++)
        if (ble_uuid_u16(&fields->uuids16[i].u) == SERVICE_HID)
            device->hid = true;
    if (fields->flags & (BLE_HS_ADV_F_DISC_LTD | BLE_HS_ADV_F_DISC_GEN))
        device->discoverable = true;
}

// What a device tells comes in several pieces: here they are put together, by address.
static void on_advertisement(const struct ble_gap_disc_desc *heard)
{
    struct ble_hs_adv_fields fields;
    if (ble_hs_adv_parse_fields(&fields, heard->data, heard->length_data) != 0)
        return;
    bool first = false;
    taskENTER_CRITICAL(&found_lock);
    found_t *device = find_or_add(&heard->addr);
    if (device != NULL) {
        add_fields(device, &fields);
        device->last_heard = esp_timer_get_time();
        if (heard->rssi != 127)     // 127: not measured
            device->strongest = MAX(device->strongest, heard->rssi);
        first = !keyboard_seen && is_keyboard(device) && device->discoverable;
        keyboard_seen |= first;
    }
    taskEXIT_CRITICAL(&found_lock);
    if (first)
        post(LINK_KEYBOARD_SEEN, 0, BLE_HS_CONN_HANDLE_NONE);
}

// Runs in NimBLE's task: it must not block.
static int on_gap_event(struct ble_gap_event *event, void *arg)
{
    switch (event->type) {
    case BLE_GAP_EVENT_DISC:
        on_advertisement(&event->disc);
        break;
    case BLE_GAP_EVENT_LINK_ESTAB:
        own_interval = false;
        post(LINK_CONNECTED, event->link_estab.status, event->link_estab.conn_handle);
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        post(LINK_DISCONNECTED, event->disconnect.reason, event->disconnect.conn.conn_handle);
        break;
    case BLE_GAP_EVENT_PASSKEY_ACTION:
        post(LINK_SHOW_NUMBER, event->passkey.params.action, event->passkey.conn_handle);
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        post(LINK_ENCRYPTED, event->enc_change.status, event->enc_change.conn_handle);
        break;
    case BLE_GAP_EVENT_CONN_UPDATE:
        post(LINK_UPDATED, event->conn_update.status, event->conn_update.conn_handle);
        break;
    case BLE_GAP_EVENT_CONN_UPDATE_REQ:
    case BLE_GAP_EVENT_L2CAP_UPDATE_REQ:
        if (!own_interval)
            break;
        printf("the keyboard asked for another interval: refused\n");
        return BLE_ERR_CONN_PARMS;
    case BLE_GAP_EVENT_NOTIFY_RX:
        post_report(event->notify_rx.om, event->notify_rx.attr_handle,
                    event->notify_rx.conn_handle);
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING:
        post(LINK_PAIRED_AGAIN, 0, event->repeat_pairing.conn_handle);
        return BLE_GAP_REPEAT_PAIRING_IGNORE;
    }
    return 0;
}

static void on_sync(void)
{
    int status = ble_hs_util_ensure_addr(0);
    if (status == 0)
        status = ble_hs_id_infer_auto(0, &own_address_type);
    post(LINK_READY, status, BLE_HS_CONN_HANDLE_NONE);
}

static void on_reset(int reason)
{
    printf("NimBLE lost the controller and starts again: 0x%x\n", reason);
}

static void nimble_task(void *arg)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static bool connect_c6(void)
{
    const int64_t start = esp_timer_get_time();
    // Both return a negative errno.
    int err = eh_host_init(NULL);
    if (err == 0)
        err = eh_host_connect_to_slave();
    if (err != 0) {
        printf("FAILED: connecting to the C6: %s\n", strerror(-err));
        return false;
    }
    // An older firmware than 1.0.0 announces 0 and never answers the request below.
    if (eh_host_mcu_transport_get_fw_version() == 0) {
        printf("FAILED: the C6 has an old firmware: run bringup/c6-update\n");
        return false;
    }
    eh_host_coprocessor_fwver_t told;
    if (!ok("reading the C6's version", eh_host_sys_get_cp_fw_version(&told)))
        return false;
    const uint32_t version = EH_VERSION_VAL(told.major1, told.minor1, told.patch1);
    printf("C6 ready in %d ms, firmware " EH_VERSION_PRINTF_FMT "\n", ms_since(start),
           EH_VERSION_PRINTF_ARGS(version));
    if (version != C6_VERSION) {
        printf("FAILED: it must be " EH_VERSION_PRINTF_FMT ": run bringup/c6-update\n",
               EH_VERSION_PRINTF_ARGS(C6_VERSION));
        return false;
    }
    return true;
}

static void configure_nimble(void)
{
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    // We can show a number but not type one, so the keyboard types it.
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_DISPLAY_ONLY;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_store_config_init();
}

bool link_start_c6(void)
{
    return ok("NVS", nvs_flash_init()) && ok("event loop", esp_event_loop_create_default()) &&
           connect_c6();
}

bool link_start(void)
{
    events = xQueueCreate(MAX_EVENTS, sizeof(link_event_t));
    if (events == NULL) {
        printf("FAILED: no memory for the events\n");
        return false;
    }
    if (!link_start_c6())
        return false;
    const int64_t start = esp_timer_get_time();
    esp_hosted_bt_host_stack_cfg_t stack = ESP_HOSTED_BT_HOST_STACK_CONFIG_DEFAULT();
    if (!ok("starting the C6's Bluetooth", esp_hosted_bt_host_stack_setup(&stack)) ||
        !ok("starting NimBLE", nimble_port_init()))
        return false;
    configure_nimble();
    if (!nimble_ok("our name", ble_svc_gap_device_name_set("Two of Hearts")))
        return false;
    nimble_port_freertos_init(nimble_task);

    link_event_t event;
    if (!wait_for(LINK_READY, READY_TIMEOUT_MS, &event)) {
        printf("FAILED: NimBLE and the C6 didn't get in step in %d ms\n", READY_TIMEOUT_MS);
        return false;
    }
    if (!nimble_ok("our Bluetooth address", event.status))
        return false;
    printf("Bluetooth ready in %d ms\n", ms_since(start));
    return true;
}

bool link_forget_all(void)
{
    return nimble_ok("forgetting the old pairings", ble_store_clear());
}

static void print_address(const ble_addr_t *address)
{
    const uint8_t *b = address->val;
    const char *kind = BLE_ADDR_IS_RPA(address)      ? "changes with time"
                       : BLE_ADDR_IS_NRPA(address)   ? "random, changes with time"
                       : BLE_ADDR_IS_STATIC(address) ? "random, fixed"
                                                     : "public";
    printf("%02x:%02x:%02x:%02x:%02x:%02x (%s)", b[5], b[4], b[3], b[2], b[1], b[0], kind);
}

// Prints every keyboard and gives the strongest one in pairing mode, or NULL.
static const found_t *choose(int64_t search_end)
{
    const found_t *best = NULL;
    for (int i = 0; i < found_count; i++) {
        const found_t *device = &found[i];
        if (!is_keyboard(device))
            continue;
        printf("found \"%s\", ", device->keyboard.name);
        print_address(&device->keyboard.address);
        const bool silent = search_end - device->last_heard > SILENT_MS * 1000LL;
        printf(", appearance 0x%04x, HID service %s, %d dBm%s%s\n", device->appearance,
               device->hid ? "yes" : "not told", device->strongest,
               device->discoverable ? "" : ", NOT in pairing mode",
               silent ? ", no longer heard" : "");
        if (device->discoverable && !silent && (best == NULL || device->strongest > best->strongest))
            best = device;
    }
    return best;
}

bool link_search(link_keyboard_t *keyboard)
{
    // No search is running, so nobody else touches these.
    found_count = 0;
    keyboard_seen = false;
    xQueueReset(events);
    // Active: it also asks each device for its second piece, often the one with the name.
    const struct ble_gap_disc_params params = {
        .itvl = LINK_SCAN_INTERVAL, .window = LINK_SCAN_WINDOW,
        .passive = 0, .filter_duplicates = 0};
    if (!nimble_ok("searching", ble_gap_disc(own_address_type, BLE_HS_FOREVER, &params,
                                             on_gap_event, NULL)))
        return false;
    link_event_t event;
    const bool keyboard_was_seen = wait_for(LINK_KEYBOARD_SEEN, SEARCH_TIMEOUT_MS, &event);
    if (keyboard_was_seen)
        vTaskDelay(pdMS_TO_TICKS(SEARCH_MORE_MS));
    const int64_t search_end = esp_timer_get_time();
    if (!nimble_ok("ending the search", ble_gap_disc_cancel()))
        return false;

    // An advertisement already on its way may still arrive.
    taskENTER_CRITICAL(&found_lock);
    keyboard_seen = true;
    taskEXIT_CRITICAL(&found_lock);
    vTaskDelay(pdMS_TO_TICKS(100));

    const found_t *best = choose(search_end);
    printf("%d Bluetooth devices heard%s\n", found_count,
           found_count == MAX_FOUND ? ", maybe more: the list is full" : "");
    if (best == NULL) {
        printf("FAILED: no keyboard in pairing mode%s\n",
               keyboard_was_seen ? " at the end of the search" : " was heard");
        return false;
    }
    *keyboard = best->keyboard;
    printf("taking \"%s\"\n", keyboard->name);
    return true;
}

bool link_disconnect(void)
{
    if (connection == BLE_HS_CONN_HANDLE_NONE)
        return true;
    const int status = ble_gap_terminate(connection, BLE_ERR_REM_USER_CONN_TERM);
    // Already closing, or closed: its event is on the way or in the queue.
    if (status != 0 && status != BLE_HS_EALREADY && status != BLE_HS_ENOTCONN)
        return nimble_ok("disconnecting", status);
    link_event_t event;
    if (!wait_for(LINK_DISCONNECTED, DISCONNECT_TIMEOUT_MS, &event)) {
        printf("FAILED: the connection didn't end in %d ms\n", DISCONNECT_TIMEOUT_MS);
        return false;
    }
    return true;
}

static bool show_number(int action)
{
    if (action != BLE_SM_IOACT_DISP) {
        printf("FAILED: the pairing asks for something else than showing a number: %d\n", action);
        return false;
    }
    struct ble_sm_io answer = {.action = BLE_SM_IOACT_DISP, .passkey = esp_random() % 1000000};
    printf("\n    TYPE THIS NUMBER ON THE KEYBOARD, THEN ENTER:   %06" PRIu32 "\n\n",
           answer.passkey);
    return nimble_ok("giving NimBLE the number", ble_sm_inject_io(connection, &answer));
}

static bool read_keys(const ble_addr_t *address, struct ble_store_value_sec *keys)
{
    const struct ble_store_key_sec key = {.peer_addr = *address};
    return nimble_ok("reading the pairing's keys", ble_store_read_peer_sec(&key, keys));
}

bool link_same_keys(const link_keyboard_t *keyboard)
{
    struct ble_store_value_sec keys;
    if (!read_keys(&keyboard->address, &keys))
        return false;
    if (memcmp(keys.ltk, first_keys.ltk, sizeof(keys.ltk)) != 0) {
        printf("FAILED: the keyboard was paired again without our asking\n");
        return false;
    }
    return true;
}

// Reads how the pairing went, and the keyboard's permanent address.
static bool read_pairing(link_keyboard_t *keyboard, bool number_shown, int ms)
{
    struct ble_gap_conn_desc description;
    if (!nimble_ok("reading the connection", ble_gap_conn_find(connection, &description)))
        return false;
    keyboard->address = description.peer_id_addr;

    if (!read_keys(&keyboard->address, &first_keys))
        return false;
    printf("paired in %d ms, %s; Secure Connections: %s; key of %u bytes, %s\n", ms,
           description.sec_state.authenticated ? "with the number typed"
           : number_shown                      ? "number shown but NOT confirmed"
                                               : "WITHOUT a number",
           first_keys.sc ? "yes" : "no", description.sec_state.key_size,
           description.sec_state.bonded ? "kept" : "NOT kept");
    printf("its permanent address: ");
    print_address(&keyboard->address);
    printf("\n");
    return true;
}

static link_pairing_t pairing_failure(int status)
{
    printf("pairing failed: %s (0x%x)\n", link_status_words(status), status);
    const bool refused = status == BLE_HS_SM_US_ERR(BLE_SM_ERR_AUTHREQ) ||
                         status == BLE_HS_SM_PEER_ERR(BLE_SM_ERR_AUTHREQ) ||
                         status == BLE_HS_SM_PEER_ERR(BLE_SM_ERR_PAIR_NOT_SUPP);
    return refused ? LINK_PAIRING_REFUSED : LINK_PAIRING_FAILED;
}

// From the connection to the end of the pairing.
static link_pairing_t follow_pairing(link_keyboard_t *keyboard)
{
    const int64_t start = esp_timer_get_time();
    const int status = ble_gap_security_initiate(connection);
    // Already: the keyboard asked first.
    if (status != 0 && status != BLE_HS_EALREADY)
        return pairing_failure(status);

    bool number_shown = false;
    link_event_t event;
    while (link_wait(&event, start + PAIR_TIMEOUT_MS * 1000LL)) {
        switch (event.type) {
        case LINK_SHOW_NUMBER:
            if (!show_number(event.status))
                return LINK_BROKEN;
            number_shown = true;
            break;
        case LINK_ENCRYPTED:
            if (event.status != 0)
                return pairing_failure(event.status);
            return read_pairing(keyboard, number_shown, (event.time - start) / 1000)
                       ? LINK_PAIRED : LINK_BROKEN;
        case LINK_DISCONNECTED:
            return pairing_failure(event.status);
        default:
            break;
        }
    }
    return pairing_failure(BLE_HS_ETIMEOUT);
}

link_pairing_t link_pair(link_keyboard_t *keyboard, bool number)
{
    ble_hs_cfg.sm_mitm = number;
    xQueueReset(events);
    if (!nimble_ok("connecting", ble_gap_connect(own_address_type, &keyboard->address,
                                                 CONNECT_TIMEOUT_MS, NULL, on_gap_event, NULL)))
        return LINK_BROKEN;
    link_event_t event;
    // NimBLE reports the end of its own time limit too; the extra time is for that report.
    if (!wait_for(LINK_CONNECTED, CONNECT_TIMEOUT_MS + 5000, &event)) {
        printf("FAILED: NimBLE never reported the connection\n");
        return LINK_BROKEN;
    }
    if (event.status != 0) {
        printf("connecting failed: %s (0x%x)\n", link_status_words(event.status), event.status);
        return LINK_PAIRING_FAILED;
    }
    connection = event.connection;
    const link_pairing_t result = follow_pairing(keyboard);
    if (result != LINK_PAIRED && !link_disconnect())
        return LINK_BROKEN;
    return result;
}

bool link_paired_keyboard(link_keyboard_t *keyboard)
{
    ble_addr_t addresses[MYNEWT_VAL(BLE_STORE_MAX_BONDS)];
    int count;
    if (!nimble_ok("reading the pairings", ble_store_util_bonded_peers(addresses, &count,
                                                                       MYNEWT_VAL(BLE_STORE_MAX_BONDS))))
        return false;
    if (count != 1) {
        printf("FAILED: one paired keyboard expected after the reset, found %d\n", count);
        return false;
    }
    *keyboard = (link_keyboard_t){.address = addresses[0]};
    return read_keys(&keyboard->address, &first_keys);
}

// From the connection of a paired keyboard to its encryption.
static bool encrypt(const link_keyboard_t *keyboard)
{
    const int status = ble_gap_security_initiate(connection);
    // Already: the keyboard asked first.
    if (status != 0 && status != BLE_HS_EALREADY)
        return nimble_ok("encrypting with the kept keys", status);
    const int64_t deadline = esp_timer_get_time() + PAIR_TIMEOUT_MS * 1000LL;
    link_event_t event;
    while (link_wait(&event, deadline)) {
        switch (event.type) {
        case LINK_ENCRYPTED:
            return nimble_ok("encrypting with the kept keys", event.status) &&
                   link_same_keys(keyboard);
        case LINK_DISCONNECTED:
            return nimble_ok("encrypting: disconnected", event.status);
        case LINK_SHOW_NUMBER:
        case LINK_PAIRED_AGAIN:
            printf("FAILED: a new pairing was asked for, though the keyboard has our keys\n");
            return false;
        case LINK_REPORT:
            printf("a report came before the encryption, and is lost\n");
            break;
        default:
            break;
        }
    }
    return nimble_ok("encrypting with the kept keys", BLE_HS_ETIMEOUT);
}

// Ends an attempt to connect. False if it connected in the meantime, which is an error to report.
static bool cancel_connecting(void)
{
    const int status = ble_gap_conn_cancel();
    link_event_t event;
    if (status != 0 && status != BLE_HS_EALREADY)
        return nimble_ok("ending the wait for the keyboard", status);
    if (!wait_for(LINK_CONNECTED, 5000, &event)) {
        printf("FAILED: NimBLE never reported the end of the wait\n");
        return false;
    }
    if (event.status == 0) {
        connection = event.connection;
        printf("FAILED: the keyboard connected just as the time ended\n");
        return false;
    }
    return true;
}

link_return_t link_await(const link_keyboard_t *keyboard, int timeout_ms, int64_t *connected_at)
{
    const int64_t deadline = esp_timer_get_time() + timeout_ms * 1000LL;
    // NimBLE's own values, but for the first two.
    const struct ble_gap_conn_params params = {
        .scan_itvl = LINK_SCAN_INTERVAL, .scan_window = LINK_SCAN_WINDOW,
        .itvl_min = BLE_GAP_INITIAL_CONN_ITVL_MIN, .itvl_max = BLE_GAP_INITIAL_CONN_ITVL_MAX,
        .latency = BLE_GAP_INITIAL_CONN_LATENCY,
        .supervision_timeout = BLE_GAP_INITIAL_SUPERVISION_TIMEOUT};
    while (true) {
        // No time limit: the radio waits for the keyboard's own call, as the OS will do.
        if (!nimble_ok("waiting for the keyboard",
                       ble_gap_connect(own_address_type, &keyboard->address, BLE_HS_FOREVER, &params,
                                       on_gap_event, NULL)))
            return LINK_BACK_FAILED;
        link_event_t event;
        if (!wait_for(LINK_CONNECTED, (deadline - esp_timer_get_time()) / 1000, &event))
            return cancel_connecting() ? LINK_NOT_BACK : LINK_BACK_FAILED;
        if (event.status == 0) {
            connection = event.connection;
            *connected_at = event.time;
            return encrypt(keyboard) ? LINK_BACK : LINK_BACK_FAILED;
        }
        printf("connecting failed, trying again: %s (0x%x)\n", link_status_words(event.status),
               event.status);
    }
}
