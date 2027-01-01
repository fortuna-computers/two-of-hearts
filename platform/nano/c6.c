/* The driver c6: the link to the ESP32-C6, over SDIO, with Espressif's library esp_hosted.
 *
 * Neither connecting nor stopping can be interrupted, so each runs in a thread of its own. Stopping
 * may never end: after a connection in which the C6 said nothing, the library waits for its thread
 * sdio_write, which itself waits for the C6's first message. */
#include "c6.h"

#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "bt.h"
#include "driver/gpio.h"
#include "eh_common_fw_version.h"
#include "eh_host_core.h"
#include "eh_host_event.h"
#include "eh_host_feat_system.h"
#include "eh_host_mcu_transport_init_event.h"
#include "esp_err.h"
#include "esp_event.h"
#include "log.h"
#include "platform.h"
#include "wifi.h"

#define STACK 8192
#define POLL_MS 10
#define RESET_PIN GPIO_NUM_54

/* The C6 must run the library's own version. */
#define FIRMWARE EH_VERSION_VAL(3, 1, 0)
#define FIRMWARE_TEXT "3.1.0"

/* The library's own limits, added up, are below 25 s. */
#define CONNECT_LIMIT_US (30 * 1000 * 1000)
#define DISCONNECT_LIMIT_US (5 * 1000 * 1000)

typedef enum { C6_STOPPED, C6_CONNECTING, C6_READY, C6_WRONG_FIRMWARE, C6_STUCK } C6State;
static const char *const state_names[] = { "stopped", "connecting", "ready", "wrong firmware",
                                           "stuck", NULL };

static Lock c6_lock; /* covers these three. Never held during a call of the library */
static C6State state;
static char firmware[24];
static unsigned connect_ms;

static atomic_bool connecting, disconnecting; /* the threads */
static atomic_bool announced; /* the C6 has said that it started, since we started it */

static void set_state(C6State new_state)
{
    lock(&c6_lock);
    state = new_state;
    unlock(&c6_lock);
}

static C6State get_state(void)
{
    lock(&c6_lock);
    C6State now = state;
    unlock(&c6_lock);
    return now;
}

bool c6_ready(void)
{
    return get_state() == C6_READY;
}

/* False if the thread still runs after limit_us. */
static bool wait_end(const atomic_bool *running, uint64_t limit_us)
{
    uint64_t start_us = time_now_us();

    while (atomic_load(running)) {
        if (time_now_us() - start_us > limit_us)
            return false;
        thread_sleep(POLL_MS);
    }
    return true;
}

/* ---- Connecting, in the thread c6 ---- */

/* In IDF's thread for events: the link broke. */
static void transport_failed(void *unused, esp_event_base_t base, int32_t id, void *data)
{
    (void)unused, (void)base, (void)id, (void)data;
    driver_ask_restart(&c6_driver);
}

/* The same thread: the C6 started. Once it was us. After that it did so by itself, and has forgotten all
 * that we asked of it. */
static void c6_started(void *unused, esp_event_base_t base, int32_t id, void *data)
{
    (void)unused, (void)base, (void)id, (void)data;
    if (!atomic_exchange(&announced, true))
        return;
    log_error("c6", "the C6 restarted by itself");
    driver_ask_restart(&c6_driver);
}

static void set_firmware(const char *text)
{
    lock(&c6_lock);
    snprintf(firmware, sizeof firmware, "%s", text);
    unlock(&c6_lock);
}

/* Trying again can't help, so this isn't a failure of the driver. */
static void refuse_firmware(const char *text)
{
    set_firmware(text);
    set_state(C6_WRONG_FIRMWARE);
    log_error("c6", "the C6 has firmware %s, not " FIRMWARE_TEXT ": run bringup/c6-update", text);
}

/* False if the C6 doesn't answer. */
static bool check_firmware(void)
{
    eh_host_coprocessor_fwver_t told;
    char text[sizeof firmware];

    /* One older than 1.0.0 announces 0, and never answers the question below. */
    if (eh_host_mcu_transport_get_fw_version() == 0) {
        refuse_firmware("older than 1.0.0");
        return true;
    }
    esp_err_t e = eh_host_sys_get_cp_fw_version(&told);
    if (e != ESP_OK) {
        log_error("c6", "reading its firmware's version: %s", esp_err_to_name(e));
        return false;
    }
    snprintf(text, sizeof text, "%" PRIu32 ".%" PRIu32 ".%" PRIu32, (uint32_t)told.major1,
             (uint32_t)told.minor1, (uint32_t)told.patch1);
    if (EH_VERSION_VAL(told.major1, told.minor1, told.patch1) != FIRMWARE) {
        refuse_firmware(text);
        return true;
    }
    set_firmware(text);
    return true;
}

static bool connect(void)
{
    uint64_t start_us = time_now_us();

    /* The library's two calls return a negative errno. */
    int error = eh_host_init(NULL);
    if (error == 0) {
        esp_err_t e = esp_event_handler_register(EH_HOST_EVENT, EH_HOST_EVENT_TRANSPORT_FAILURE,
                                                 transport_failed, NULL);
        if (e == ESP_OK)
            e = esp_event_handler_register(EH_HOST_EVENT, EH_HOST_EVENT_CP_INIT, c6_started, NULL);
        if (e != ESP_OK) {
            log_error("c6", "esp_event_handler_register: %s", esp_err_to_name(e));
            return false;
        }
        error = eh_host_connect_to_slave();
    }
    unsigned took_ms = (unsigned)((time_now_us() - start_us) / 1000);
    if (error != 0) {
        log_error("c6", "no connection after %u ms: %s", took_ms, strerror(-error));
        return false;
    }
    if (!check_firmware())
        return false;

    lock(&c6_lock);
    connect_ms = (unsigned)((time_now_us() - start_us) / 1000);
    bool ready = state == C6_CONNECTING;
    if (ready)
        state = C6_READY;
    unlock(&c6_lock);
    if (ready) {
        log_info("c6", "ready, firmware " FIRMWARE_TEXT " (%u ms)", connect_ms);
        bt_c6_ready();
        wifi_c6_ready();
    }
    return true;
}

static void run_connect(void *unused)
{
    (void)unused;
    if (!connect())
        driver_ask_restart(&c6_driver);
    atomic_store(&connecting, false);
}

/* ---- Start and stop ---- */

static void run_disconnect(void *unused)
{
    (void)unused;
    int error = eh_host_deinit();
    if (error != 0)
        log_error("c6", "eh_host_deinit: %s", strerror(-error));
    atomic_store(&disconnecting, false);
}

static void give_up(const char *what)
{
    set_state(C6_STUCK);
    log_error("c6", "%s didn't end; only a restart of the computer helps", what);
}

static void stop(void)
{
    if (!wait_end(&connecting, CONNECT_LIMIT_US)) {
        give_up("connecting");
        return;
    }
    /* Their only error is that it wasn't registered. */
    esp_event_handler_unregister(EH_HOST_EVENT, EH_HOST_EVENT_TRANSPORT_FAILURE, transport_failed);
    esp_event_handler_unregister(EH_HOST_EVENT, EH_HOST_EVENT_CP_INIT, c6_started);

    atomic_store(&disconnecting, true);
    if (!thread_create("c6-stop", run_disconnect, NULL, STACK, PRIORITY_NORMAL)) {
        atomic_store(&disconnecting, false);
        give_up("without memory for a thread, stopping");
        return;
    }
    if (wait_end(&disconnecting, DISCONNECT_LIMIT_US))
        set_state(C6_STOPPED);
    else
        give_up("stopping");
}

/* Doesn't wait for the C6, which takes about two seconds. */
static Error start(void)
{
    if (get_state() == C6_STUCK) {
        log_error("c6", "it didn't stop before: only a restart of the computer helps");
        return ERROR_NO_ANSWER;
    }
    lock(&c6_lock);
    state = C6_CONNECTING;
    firmware[0] = '\0';
    connect_ms = 0;
    unlock(&c6_lock);

    atomic_store(&announced, false);
    atomic_store(&connecting, true);
    if (thread_create("c6", run_connect, NULL, STACK, PRIORITY_NORMAL))
        return OK;
    atomic_store(&connecting, false);
    set_state(C6_STOPPED);
    return ERROR_NO_MEMORY;
}

void c6_init(void)
{
    lock_init(&c6_lock);
}

void c6_hold_reset(bool hold)
{
    if (hold) {
        gpio_set_level(RESET_PIN, 0);
        gpio_set_direction(RESET_PIN, GPIO_MODE_OUTPUT);
        gpio_hold_en(RESET_PIN);
    } else {
        gpio_hold_dis(RESET_PIN);
        gpio_set_level(RESET_PIN, 1);
    }
}

static const Value values[] = {
    { "link", VALUE_NAMED, &state, .names = state_names },
    { "firmware", VALUE_TEXT, firmware, .help = "of the C6" },
    { "connect_ms", VALUE_UNSIGNED, &connect_ms, .help = "how long the last connection took" },
    { 0 },
};

Driver c6_driver = {
    .part = { .name = "c6", .lock = &c6_lock, .values = values },
    .type = NULL,
    .start = start,
    .stop = stop,
};
