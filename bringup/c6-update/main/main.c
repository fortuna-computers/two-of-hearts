// Updates the ESP32-C6's firmware over SDIO to the version of the P4's driver, with the image built
// in bringup/c6-firmware. It sends nothing if the C6 already has that version, and never tries
// twice: after sending it restarts the P4, and that start only checks the result.
//
// Never reset or flash the board between "sending" and the RESULT line.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "eh_common_caps.h"
#include "eh_common_fw_version.h"
#include "eh_host_core.h"
#include "eh_host_cp_ota.h"
#include "eh_host_feat_system.h"
#include "eh_host_mcu_transport_init_event.h"
#include "eh_host_sys.h"
#include "esp_err.h"
#include "esp_event.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "image.h"

// Sends even when the C6 already has the version: for a firmware rebuilt with other settings.
#ifndef FORCE_UPDATE
#define FORCE_UPDATE false
#endif

#define DRIVER_VERSION \
    EH_VERSION_VAL(PROJECT_VERSION_MAJOR_1, PROJECT_VERSION_MINOR_1, PROJECT_VERSION_PATCH_1)
// Before it, the C6 switches to the new firmware by itself, without the activate call.
#define FIRST_VERSION_WITH_ACTIVATE EH_VERSION_VAL(2, 6, 0)

#define CHUNK_BYTES 1400
_Static_assert(CHUNK_BYTES <= EH_HOST_CP_OTA_CHUNK_MAX, "the library refuses larger pieces");

// Time to start "make log", which resets the board, before anything is sent.
#define WAIT_BEFORE_MS 10000
// The C6 restarts some seconds after the last call, and connecting again resets it: too early, and
// it would be reset while it switches.
#define WAIT_AFTER_MS 10000

typedef enum { DONE_OK, DONE_FAILED, RESTART } outcome_t;

static int ms_since(int64_t start)
{
    return (esp_timer_get_time() - start) / 1000;
}

// A failure ends the test without stopping the library: after a failed connection,
// eh_host_deinit() never returns.
static bool connect_c6(void)
{
    const int64_t start = esp_timer_get_time();
    // Both return a negative errno.
    int err = eh_host_init(NULL);
    if (err != 0) {
        printf("FAILED: starting the library: %s\n", strerror(-err));
        return false;
    }
    err = eh_host_connect_to_slave();
    if (err != 0) {
        printf("FAILED: connecting to the C6, after %d ms: %s\n", ms_since(start), strerror(-err));
        return false;
    }
    printf("connected in %d ms, with the C6's reset\n", ms_since(start));

    const uint8_t chip = eh_host_mcu_transport_get_chip_id();
    if (chip != EH_PRIV_FIRMWARE_CHIP_ESP32C6) {
        printf("FAILED: the chip is 0x%02x, not an ESP32-C6 (0x%02x)\n", chip,
               EH_PRIV_FIRMWARE_CHIP_ESP32C6);
        return false;
    }
    return true;
}

// 0 means older than 1.0.0: such a firmware announces no version and never answers the request.
static bool read_version(uint32_t *version)
{
    *version = 0;
    if (eh_host_mcu_transport_get_fw_version() == 0) {
        printf("firmware on the C6: older than 1.0.0\n");
        return true;
    }
    eh_host_coprocessor_fwver_t told;
    const esp_err_t err = eh_host_sys_get_cp_fw_version(&told);
    if (err != ESP_OK) {
        printf("FAILED: reading the firmware version: %s\n", esp_err_to_name(err));
        return false;
    }
    *version = EH_VERSION_VAL(told.major1, told.minor1, told.patch1);
    printf("firmware on the C6: " EH_VERSION_PRINTF_FMT "\n", EH_VERSION_PRINTF_ARGS(*version));
    return true;
}

static bool check_capabilities(void)
{
    const uint8_t caps = eh_host_mcu_transport_get_capabilities();
    const bool wifi = caps & ESP_WLAN_SDIO_SUPPORT;
    const bool bluetooth = caps & ESP_BT_SDIO_SUPPORT;
    printf("capabilities: 0x%02x, extended 0x%08lx\n", caps,
           (unsigned long)eh_host_mcu_transport_get_ext_capabilities());
    printf("Wi-Fi over SDIO: %s; Bluetooth over SDIO: %s%s\n", wifi ? "yes" : "no",
           bluetooth ? "yes" : "no", caps & ESP_BLE_ONLY_SUPPORT ? ", LE only" : "");
    if (!wifi || !bluetooth)
        printf("FAILED: the firmware must have both\n");
    return wifi && bluetooth;
}

static bool call_ok(const char *call, size_t sent, esp_err_t err)
{
    if (err != ESP_OK)
        printf("FAILED: %s, at byte %zu: %s (0x%x)\n", call, sent, esp_err_to_name(err), err);
    return err == ESP_OK;
}

static bool send_pieces(void)
{
    const size_t size = image_size();
    size_t next_report = size / 10;
    for (size_t sent = 0; sent < size;) {
        const size_t left = size - sent;
        const size_t piece = left < CHUNK_BYTES ? left : CHUNK_BYTES;
        if (!call_ok("write", sent, eh_host_cp_ota_write(image_data() + sent, piece)))
            return false;
        sent += piece;
        if (sent >= next_report) {
            printf("sent %zu of %zu bytes\n", sent, size);
            next_report += size / 10;
        }
    }
    return true;
}

static bool send_image(uint32_t old_version)
{
    const size_t size = image_size();
    printf("sending: don't reset the board until the RESULT line\n");
    const int64_t start = esp_timer_get_time();
    if (!call_ok("begin", 0, eh_host_cp_ota_begin()))
        return false;
    printf("begin took %d ms\n", ms_since(start));
    if (!send_pieces() || !call_ok("end", size, eh_host_cp_ota_end()))
        return false;
    if (old_version >= FIRST_VERSION_WITH_ACTIVATE &&
        !call_ok("activate", size, eh_host_cp_ota_activate()))
        return false;
    printf("the C6 accepted the image, in %d ms\n", ms_since(start));
    return true;
}

// Only a start by hand (power, reset button, make flash, make log) may send. Any other is our own
// restart, or a crash that would otherwise repeat the update forever.
static bool started_by_hand(void)
{
    const esp_reset_reason_t reason = esp_reset_reason();
    printf("reset reason: %d\n", reason);
    return reason == ESP_RST_POWERON || reason == ESP_RST_EXT;
}

static outcome_t update(void)
{
    const bool may_send = started_by_hand();
    uint32_t version;
    if (!image_check() || !connect_c6() || !read_version(&version))
        return DONE_FAILED;

    if (version == DRIVER_VERSION && !(FORCE_UPDATE && may_send)) {
        printf("already the driver's version: nothing to send\n");
        return check_capabilities() ? DONE_OK : DONE_FAILED;
    }
    if (!may_send) {
        printf("FAILED: the update didn't take, and it is not sent again\n");
        return DONE_FAILED;
    }

    printf("sending starts in %d s\n", WAIT_BEFORE_MS / 1000);
    vTaskDelay(pdMS_TO_TICKS(WAIT_BEFORE_MS));
    if (!send_image(version))
        return DONE_FAILED;
    printf("waiting %d s for the C6 to restart, then restarting the P4\n", WAIT_AFTER_MS / 1000);
    vTaskDelay(pdMS_TO_TICKS(WAIT_AFTER_MS));
    return RESTART;
}

void app_main(void)
{
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    const outcome_t outcome = update();
    if (outcome == RESTART)
        esp_restart();
    printf("RESULT: %s\n", outcome == DONE_OK ? "ok" : "failed");
}
