#include "net.h"

#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "eh_common_fw_version.h"
#include "eh_host_core.h"
#include "eh_host_feat_system.h"
#include "eh_host_mcu_transport_init_event.h"
#include "esp_err.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "nvs_flash.h"

// Adds a letter to the password, in RAM only, to see a refusal.
#define WRONG_PASSWORD false

// What the C6 must run (2.4b1).
#define C6_VERSION EH_VERSION_VAL(3, 1, 0)

#define ADDRESS_TIMEOUT_MS 20000
#define DISCONNECT_TIMEOUT_MS 5000
#define MAX_FOUND 40

#define GOT_ADDRESS BIT0
#define DISCONNECTED BIT1

// network.txt: the name, then the password, one per line.
extern const char network_txt[] asm("_binary_network_txt_start");

static EventGroupHandle_t events;
static wifi_config_t config;
static int64_t associated_at;
static atomic_int last_reason;
static atomic_bool established;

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

static const char *reason_words(int reason)
{
    switch (reason) {
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_MIC_FAILURE:
        return "probably a wrong password";
    case WIFI_REASON_NO_AP_FOUND:
        return "no access point with this name";
    case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
    case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
        return "the network's security is below WPA2, or not supported";
    case WIFI_REASON_BEACON_TIMEOUT:
        return "the access point is no longer heard";
    default:
        return "see wifi_err_reason_t";
    }
}

static const char *security_name(wifi_auth_mode_t mode)
{
    switch (mode) {
    case WIFI_AUTH_OPEN: return "open";
    case WIFI_AUTH_WPA_PSK: return "WPA";
    case WIFI_AUTH_WPA2_PSK: return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK: return "WPA/WPA2";
    case WIFI_AUTH_WPA3_PSK: return "WPA3";
    case WIFI_AUTH_WPA2_WPA3_PSK: return "WPA2/WPA3";
    default: return "other";
    }
}

static const char *generation(const wifi_ap_record_t *ap)
{
    if (ap->phy_11ax)
        return "Wi-Fi 6";
    if (ap->phy_11n)
        return "Wi-Fi 4";
    return "older than Wi-Fi 4";
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *got = data;
        printf("ADDRESS " IPSTR "\n", IP2STR(&got->ip_info.ip));
        established = true;
        xEventGroupSetBits(events, GOT_ADDRESS);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        associated_at = esp_timer_get_time();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *lost = data;
        last_reason = lost->reason;
        if (atomic_exchange(&established, false)) {
            printf("LOST the connection: reason %d, %s\n", lost->reason, reason_words(lost->reason));
            esp_wifi_connect();
        }
        xEventGroupSetBits(events, DISCONNECTED);
    }
}

// Copies one line, without its end. Returns where the next one starts, or NULL if it doesn't fit.
static const char *take_line(const char *text, uint8_t *to, size_t size)
{
    const size_t length = strcspn(text, "\r\n");
    if (length == 0 || length > size)
        return NULL;
    memcpy(to, text, length);
    text += length;
    text += strspn(text, "\r");
    return *text == '\n' ? text + 1 : text;
}

static bool read_network(void)
{
    const char *next = take_line(network_txt, config.sta.ssid, sizeof(config.sta.ssid));
    // One place less, for the end of the string and for the wrong letter.
    if (next == NULL ||
        take_line(next, config.sta.password, sizeof(config.sta.password) - 1) == NULL) {
        printf("FAILED: network.txt must have the name (1 to %zu bytes) and the password (1 to %zu)\n",
               sizeof(config.sta.ssid), sizeof(config.sta.password) - 1);
        return false;
    }
    if (WRONG_PASSWORD) {
        uint8_t *password = config.sta.password;
        const size_t length = strlen((const char *)password);
        // A password of the maximum length has no room for one more: change its last letter.
        password[length < 63 ? length : 62] ^= 'x';
        printf("using a wrong password on purpose\n");
    }
    config.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    config.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    config.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    return true;
}

static bool start_c6(void)
{
    const int64_t start = esp_timer_get_time();
    // Both return a negative errno.
    int err = eh_host_init(NULL);
    if (err == 0)
        err = eh_host_connect_to_slave();
    if (err != 0) {
        printf("FAILED: connecting to the C6, after %d ms: %s\n", ms_since(start), strerror(-err));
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

bool net_start(void)
{
    // At its normal level the library prints the network's name.
    esp_log_level_set("eh_wifi", ESP_LOG_WARN);
    if (!read_network())
        return false;
    events = xEventGroupCreate();
    if (events == NULL) {
        printf("FAILED: no memory for the events\n");
        return false;
    }
    if (!ok("NVS", nvs_flash_init()) || !ok("event loop", esp_event_loop_create_default()) ||
        !ok("netif", esp_netif_init()))
        return false;
    if (esp_netif_create_default_wifi_sta() == NULL) {
        printf("FAILED: creating the Wi-Fi netif\n");
        return false;
    }
    if (!start_c6())
        return false;

    const wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    return ok("esp_wifi_init", esp_wifi_init(&init)) &&
           // By default the C6 would save the password in its flash.
           ok("esp_wifi_set_storage", esp_wifi_set_storage(WIFI_STORAGE_RAM)) &&
           ok("Wi-Fi events", esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL)) &&
           ok("address event", esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL)) &&
           ok("esp_wifi_set_mode", esp_wifi_set_mode(WIFI_MODE_STA)) &&
           ok("esp_wifi_set_config", esp_wifi_set_config(WIFI_IF_STA, &config)) &&
           ok("esp_wifi_start", esp_wifi_start()) &&
           // Asleep between beacons, the radio answers late.
           ok("esp_wifi_set_ps", esp_wifi_set_ps(WIFI_PS_NONE));
}

bool net_scan(void)
{
    static wifi_ap_record_t found[MAX_FOUND];
    uint16_t listed = MAX_FOUND;
    uint16_t total = 0;
    const int64_t start = esp_timer_get_time();
    if (!ok("scan", esp_wifi_scan_start(NULL, true)) ||
        !ok("scan count", esp_wifi_scan_get_ap_num(&total)) ||
        !ok("scan list", esp_wifi_scan_get_ap_records(&listed, found)))
        return false;
    printf("scan: %u access points in %d ms\n", total, ms_since(start));

    int ours = 0;
    for (int i = 0; i < listed; i++) {
        const wifi_ap_record_t *ap = &found[i];
        if (strncmp((const char *)ap->ssid, (const char *)config.sta.ssid, sizeof(config.sta.ssid)) != 0)
            continue;
        ours++;
        printf("ours, %d: channel %u, %d dBm, %s, %s\n", ours, ap->primary, ap->rssi,
               security_name(ap->authmode), generation(ap));
    }
    if (ours == 0)
        printf("FAILED: our network is not among the %u listed\n", listed);
    return ours > 0;
}

static bool print_connection(int64_t start)
{
    const int total = ms_since(start);
    wifi_ap_record_t ap;
    if (!ok("esp_wifi_sta_get_ap_info", esp_wifi_sta_get_ap_info(&ap)))
        return false;
    printf("connected: address after %d ms (associated after %d); channel %u, %d dBm, %s, %s\n", total,
           (int)((associated_at - start) / 1000), ap.primary, ap.rssi, security_name(ap.authmode),
           generation(&ap));
    return true;
}

bool net_connect(void)
{
    xEventGroupClearBits(events, GOT_ADDRESS | DISCONNECTED);
    const int64_t start = esp_timer_get_time();
    if (!ok("esp_wifi_connect", esp_wifi_connect()))
        return false;
    const EventBits_t bits = xEventGroupWaitBits(events, GOT_ADDRESS | DISCONNECTED, pdFALSE, pdFALSE,
                                                 pdMS_TO_TICKS(ADDRESS_TIMEOUT_MS));
    if (bits & DISCONNECTED) {
        printf("FAILED: refused after %d ms: reason %d, %s\n", ms_since(start), last_reason,
               reason_words(last_reason));
        return false;
    }
    if (!(bits & GOT_ADDRESS)) {
        printf("FAILED: no address within %d s\n", ADDRESS_TIMEOUT_MS / 1000);
        return false;
    }
    return print_connection(start);
}

bool net_disconnect(void)
{
    xEventGroupClearBits(events, DISCONNECTED);
    established = false;
    if (!ok("esp_wifi_disconnect", esp_wifi_disconnect()))
        return false;
    if (!(xEventGroupWaitBits(events, DISCONNECTED, pdFALSE, pdFALSE,
                              pdMS_TO_TICKS(DISCONNECT_TIMEOUT_MS)) & DISCONNECTED)) {
        printf("FAILED: still connected after %d s\n", DISCONNECT_TIMEOUT_MS / 1000);
        return false;
    }
    return true;
}
