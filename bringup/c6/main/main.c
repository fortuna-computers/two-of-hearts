// Asks the ESP32-C6, over SDIO, which firmware it runs: three times, with a reset of the C6 before
// each. It changes nothing on the C6, so the library's update functions must never be called here.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "eh_common_caps.h"
#include "eh_host_core.h"
#include "eh_host_feat_system.h"
#include "eh_host_mcu_transport_init_event.h"
#include "eh_host_sys.h"
#include "esp_err.h"
#include "esp_event.h"
#include "esp_timer.h"

#define ROUNDS 3

static bool same_version(const eh_host_coprocessor_fwver_t *a, const eh_host_coprocessor_fwver_t *b)
{
    return a->major1 == b->major1 && a->minor1 == b->minor1 && a->patch1 == b->patch1 &&
           a->revision == b->revision && a->prerelease == b->prerelease && a->build == b->build;
}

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
    const int ms = (esp_timer_get_time() - start) / 1000;
    if (err != 0) {
        printf("FAILED: connecting to the C6, after %d ms: %s\n", ms, strerror(-err));
        return false;
    }
    printf("connected in %d ms, with the C6's reset\n", ms);
    return true;
}

static bool read_version(eh_host_coprocessor_fwver_t *version)
{
    const esp_err_t err = eh_host_sys_get_cp_fw_version(version);
    if (err != ESP_OK) {
        printf("FAILED: reading the firmware version: %s\n", esp_err_to_name(err));
        return false;
    }
    printf("firmware: %lu.%lu.%lu (revision %ld, prerelease %ld, build %ld)\n",
           (unsigned long)version->major1, (unsigned long)version->minor1,
           (unsigned long)version->patch1, (long)version->revision, (long)version->prerelease,
           (long)version->build);
    return true;
}

// The chip that the C6 announces when the link starts.
static bool check_chip(void)
{
    const uint8_t chip = eh_host_mcu_transport_get_chip_id();
    printf("chip: 0x%02x\n", chip);
    if (chip != EH_PRIV_FIRMWARE_CHIP_ESP32C6) {
        printf("FAILED: the chip is not an ESP32-C6 (0x%02x)\n", EH_PRIV_FIRMWARE_CHIP_ESP32C6);
        return false;
    }
    return true;
}

// Only information: older firmwares leave the name empty.
static void print_chip_name(void)
{
    uint32_t id;
    char name[16];
    const esp_err_t err = eh_host_sys_get_cp_info(&id, name, sizeof(name));
    if (err != ESP_OK)
        printf("chip name: not told: %s\n", esp_err_to_name(err));
    else
        printf("chip name: \"%s\", id %lu\n", name, (unsigned long)id);
}

static void print_if_known(const char *what, const char *value)
{
    if (value[0] != '\0')
        printf("app %s: %s\n", what, value);
}

// Only information: an old firmware may not know the call.
static void print_app(void)
{
    esp_hosted_app_desc_t app;
    const esp_err_t err = eh_host_sys_get_cp_app_desc(&app);
    if (err != ESP_OK) {
        printf("app: not told: %s\n", esp_err_to_name(err));
        return;
    }
    print_if_known("version", app.version);
    print_if_known("project", app.project_name);
    print_if_known("date", app.date);
    print_if_known("IDF", app.idf_ver);
}

static void print_capabilities(void)
{
    const uint8_t caps = eh_host_mcu_transport_get_capabilities();
    printf("capabilities: 0x%02x, extended 0x%08lx\n", caps,
           (unsigned long)eh_host_mcu_transport_get_ext_capabilities());
    printf("Wi-Fi over SDIO: %s; Bluetooth over SDIO: %s%s\n",
           caps & ESP_WLAN_SDIO_SUPPORT ? "yes" : "no", caps & ESP_BT_SDIO_SUPPORT ? "yes" : "no",
           caps & ESP_BLE_ONLY_SUPPORT ? ", LE only" : "");
}

static bool ask_c6(eh_host_coprocessor_fwver_t *version)
{
    if (!(connect_c6() && check_chip()))
        return false;
    print_capabilities();
    if (eh_host_mcu_transport_get_fw_version() == 0) {
        // The request for the version came in 1.0.0, and an older firmware never answers it.
        // The chip's name and the app's description travel in the same answer.
        printf("firmware: older than 1.0.0, it doesn't tell its version\n");
        *version = (eh_host_coprocessor_fwver_t){0};
        return true;
    }
    if (!read_version(version))
        return false;
    print_chip_name();
    print_app();
    return true;
}

static bool run_round(eh_host_coprocessor_fwver_t *version)
{
    // A failure ends the test without stopping the library: after a failed connection,
    // eh_host_deinit() never returns.
    if (!ask_c6(version))
        return false;
    const int err = eh_host_deinit();
    if (err != 0)
        printf("FAILED: stopping the library: %s\n", strerror(-err));
    return err == 0;
}

static bool run_rounds(void)
{
    eh_host_coprocessor_fwver_t first, version;
    for (int round = 1; round <= ROUNDS; round++) {
        printf("--- round %d of %d\n", round, ROUNDS);
        if (!run_round(&version))
            return false;
        if (round == 1) {
            first = version;
        } else if (!same_version(&first, &version)) {
            printf("FAILED: the version is not the one of round 1\n");
            return false;
        }
    }
    return true;
}

void app_main(void)
{
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    printf("RESULT: %s\n", run_rounds() ? "ok" : "failed");
}
