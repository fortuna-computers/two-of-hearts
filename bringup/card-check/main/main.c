// How long it takes to ask whether there is a card in the microSD slot, with a card and with the
// slot empty, alone and with the 960x540 video, and whether that, or a card that goes in or out,
// disturbs the video. The lines that start with "NOW:" say what to do with the card.
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "esp_err.h"
#include "esp_ldo_regulator.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "picture.h"
#include "slot.h"

#define CHECK_PERIOD_MS 1000 // as the OS will do
#define HAND_SECONDS 180     // for someone to move the card
#define SETTLE_MS 2000       // for a card to be all the way in or out

typedef struct {
    const char *what;
    esp_err_t (*ask)(void);
    int times;
    int pause_ms; // between two of them
} question_t;

static const question_t start_card = {"start the card", slot_start_card, 20, 20};
static const question_t ask_status = {"ask its status", slot_ask_status, 500, 5};
static const question_t read_card = {"read 64 KB", slot_read, 50, 5};
static const question_t probe = {"probe", slot_probe, 500, 5};

// Asks many times. With a card every answer must be ESP_OK, and without one none may be.
static bool measure(const question_t *question, bool card_in)
{
    int64_t shortest = INT64_MAX, longest = 0, total = 0;
    int wrong = 0;
    esp_err_t err = ESP_OK, wrong_err = ESP_OK;
    for (int i = 0; i < question->times; i++) {
        const int64_t start = esp_timer_get_time();
        err = question->ask();
        const int64_t took = esp_timer_get_time() - start;
        if (took < shortest)
            shortest = took;
        if (took > longest)
            longest = took;
        total += took;
        if ((err == ESP_OK) != card_in) {
            wrong++;
            wrong_err = err;
        }
        vTaskDelay(pdMS_TO_TICKS(question->pause_ms));
    }
    printf("  %s, %d times: %" PRId64 " us on average, %" PRId64 " to %" PRId64 ", last answer %s\n",
           question->what, question->times, total / question->times, shortest, longest,
           esp_err_to_name(err));
    if (wrong > 0)
        printf("FAILED: %d wrong answers, the last one %s\n", wrong, esp_err_to_name(wrong_err));
    return wrong == 0;
}

static bool measure_with_card(void)
{
    // In this order: the start is what the other two need.
    bool ok = measure(&start_card, true);
    ok = measure(&ask_status, true) && ok;
    return measure(&read_card, true) && ok;
}

static bool measure_empty(void)
{
    const bool ok = measure(&probe, false);
    return measure(&start_card, false) && ok;
}

// Runs a step while the video is timed.
static bool with_video(const char *name, bool (*step)(void))
{
    if (!picture_restart())
        return false;
    printf("%s, with the video:\n", name);
    video_begin_measure();
    const bool ok = step();
    const video_stats_t stats = video_end_measure();
    printf("  video: ");
    return picture_report(&stats) && ok;
}

static bool alone(const char *name, bool (*step)(void))
{
    printf("%s, without the video:\n", name);
    return step();
}

// Asks once a second until the answer is the wanted one. `took` gets that answer's time.
static bool wait_for(esp_err_t (*ask)(void), bool card_in, int64_t *took)
{
    for (int i = 0; i < HAND_SECONDS * 1000 / CHECK_PERIOD_MS; i++) {
        const int64_t start = esp_timer_get_time();
        const esp_err_t err = ask();
        *took = esp_timer_get_time() - start;
        if ((err == ESP_OK) == card_in) {
            printf("  noticed in %" PRId64 " us: %s\n", *took, esp_err_to_name(err));
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(CHECK_PERIOD_MS));
    }
    printf("FAILED: nothing changed in the slot for %d s\n", HAND_SECONDS);
    return false;
}

static bool wait_until_out(void)
{
    int64_t took;
    printf("NOW: take the card out\n");
    if (!wait_for(slot_ask_status, false, &took))
        return false;
    vTaskDelay(pdMS_TO_TICKS(SETTLE_MS));
    return true;
}

static bool wait_until_in(void)
{
    int64_t took;
    printf("NOW: put the card in\n");
    if (!wait_for(slot_probe, true, &took))
        return false;
    // At once, as the OS would, though the card may still be moving.
    const int64_t start = esp_timer_get_time();
    const esp_err_t err = slot_start_card();
    printf("  started at once in %" PRId64 " us: %s\n", esp_timer_get_time() - start,
           esp_err_to_name(err));
    vTaskDelay(pdMS_TO_TICKS(SETTLE_MS));
    return true;
}

static bool power_card(void)
{
    const esp_ldo_channel_config_t config = {.chan_id = 4, .voltage_mv = 3300};
    esp_ldo_channel_handle_t ldo;
    const esp_err_t err = esp_ldo_acquire_channel(&config, &ldo);
    if (err != ESP_OK)
        printf("FAILED: LDO 4 at 3.3 V: %s\n", esp_err_to_name(err));
    vTaskDelay(pdMS_TO_TICKS(100)); // for the card to start
    return err == ESP_OK;
}

static bool find_card(void)
{
    if (slot_probe() != ESP_OK && !wait_until_in())
        return false;
    const esp_err_t err = slot_start_card();
    if (err != ESP_OK) {
        printf("FAILED: starting the card: %s\n", esp_err_to_name(err));
        return false;
    }
    slot_print_card();
    return true;
}

static bool run(void)
{
    if (!power_card() || !slot_init() || !find_card())
        return false;
    // IDF logs every start that finds no card, which takes longer than the start itself.
    esp_log_level_set("*", ESP_LOG_NONE);

    bool ok = alone("card in", measure_with_card);
    if (!wait_until_out())
        return false;
    ok = alone("slot empty", measure_empty) && ok;

    if (!picture_start())
        return false;
    ok = with_video("slot empty", measure_empty) && ok;
    ok = with_video("card goes in", wait_until_in) && ok;
    ok = with_video("card in", measure_with_card) && ok;
    ok = with_video("card goes out", wait_until_out) && ok;
    printf("NOW: the card can go back in\n");
    return ok;
}

void app_main(void)
{
    printf("RESULT: %s\n", run() ? "ok" : "failed");
}
