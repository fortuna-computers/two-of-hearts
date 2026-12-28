// The mode "trial" (MODE=trial): starts as the usual firmware does, and then lets the P4 try how the
// radio is shared between Wi-Fi and Bluetooth. A reset brings the usual sharing back.
// The messages are described in bringup/radio-together/main/share.h.
#include <stdint.h>

#include "eh_cp_feat_peer_data.h"
#include "esp_check.h"
#include "esp_coexist.h"
#include "esp_event.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "private/esp_coexist_internal.h"

#include "../../radio-together/main/share.h"

static QueueHandle_t requests;
static bool slices_off;

static void usual_sharing(void)
{
    if (slices_off)
        coex_enable();
    slices_off = false;
    esp_coex_status_bit_clear(ESP_COEX_ST_TYPE_BLE, ESP_COEX_BLE_ST_MESH_STANDBY);
    esp_coex_preference_set(ESP_COEX_PREFER_BALANCE);
}

static esp_err_t apply(uint8_t mode)
{
    usual_sharing();
    switch (mode) {
    case SHARE_USUAL:
        return ESP_OK;
    case SHARE_PREFER_WIFI:
        return esp_coex_preference_set(ESP_COEX_PREFER_WIFI);
    case SHARE_BLUETOOTH_STANDBY:
        return esp_coex_status_bit_set(ESP_COEX_ST_TYPE_BLE, ESP_COEX_BLE_ST_MESH_STANDBY);
    case SHARE_NO_SLICES:
        coex_disable();
        slices_off = true;
        return ESP_OK;
    default:
        return ESP_ERR_INVALID_ARG;
    }
}

// In which slice the radio is, each millisecond for a second.
static void sample_slices(share_answer_t *answer)
{
    for (int i = 0; i < 1000; i++) {
        const int slice = coex_schm_curr_phase_idx_get();
        if (slice >= 0 && slice < SHARE_MAX_SLICES)
            answer->slices[slice]++;
        vTaskDelay(1);
    }
}

static void share_task(void *arg)
{
    uint8_t mode;
    while (xQueueReceive(requests, &mode, portMAX_DELAY) == pdTRUE) {
        share_answer_t answer = {.mode = mode, .error = apply(mode)};
        vTaskDelay(pdMS_TO_TICKS(500));
        answer.interval = coex_schm_interval_get();
        answer.period = coex_schm_curr_period_get();
        sample_slices(&answer);
        eh_cp_feat_peer_data_send(SHARE_ANSWER, (const uint8_t *)&answer, sizeof(answer));
    }
}

// In the task that serves the P4's requests: it must be quick.
static void on_request(uint32_t id, const uint8_t *data, size_t length, void *context)
{
    if (length == 1)
        xQueueSend(requests, data, 0);
}

void app_main(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    // From here on nothing may abort: the P4 must always be able to replace this firmware.
    requests = xQueueCreate(1, 1);
    if (requests != NULL && xTaskCreate(share_task, "share", 3072, NULL, 2, NULL) == pdPASS)
        eh_cp_feat_peer_data_register_callback(SHARE_REQUEST, on_request, NULL);
}
