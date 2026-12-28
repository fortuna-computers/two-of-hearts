#include "share.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "eh_host_feat_peer_data.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#define ANSWER_TIMEOUT_MS 5000

static QueueHandle_t answers;

static void on_answer(uint32_t id, const uint8_t *data, size_t length, void *context)
{
    share_answer_t answer;
    if (length != sizeof(answer))
        return;
    memcpy(&answer, data, sizeof(answer));
    xQueueOverwrite(answers, &answer);
}

static bool start(void)
{
    if (answers != NULL)
        return true;
    answers = xQueueCreate(1, sizeof(share_answer_t));
    const esp_err_t err = answers == NULL ? ESP_ERR_NO_MEM
                                          : eh_host_peer_data_register(SHARE_ANSWER, on_answer, NULL);
    if (err != ESP_OK)
        printf("FAILED: listening to the C6's answers: %s\n", esp_err_to_name(err));
    return err == ESP_OK;
}

bool share_set(int mode)
{
    if (!start())
        return false;
    const uint8_t request = mode;
    xQueueReset(answers);
    const esp_err_t err = eh_host_peer_data_send(SHARE_REQUEST, &request, 1);
    share_answer_t answer;
    if (err != ESP_OK || xQueueReceive(answers, &answer, pdMS_TO_TICKS(ANSWER_TIMEOUT_MS)) != pdTRUE) {
        printf("FAILED: the C6 doesn't answer (%s): has it the trial firmware?\n", esp_err_to_name(err));
        return false;
    }
    printf("sharing: mode %u, %s; interval %" PRIu32 ", period %u; ms in each slice:", answer.mode,
           esp_err_to_name(answer.error), answer.interval, answer.period);
    for (int i = 0; i < SHARE_MAX_SLICES; i++)
        printf(" %u", answer.slices[i]);
    printf("\n");
    return answer.error == ESP_OK && answer.mode == mode;
}
