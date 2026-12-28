#include "cases.h"

#include <errno.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "card.h"
#include "driver/sdmmc_host.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "file_test.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "keyboard.h"
#include "lwip/sockets.h"
#include "picture.h"
#include "share.h"

#define PORT 5002
#define CARD_KHZ SDMMC_FREQ_HIGHSPEED

// Core 1 is the video's. Under the network's tasks: the card only waits for its DMA.
#define CORE 0
#define CARD_PRIORITY 4
#define CARD_STACK 4096
#define COMMANDS_PRIORITY 6
#define COMMANDS_STACK 6144

typedef enum { CARD_IDLE, CARD_READ, CARD_WRITE } card_use_t;

static void *block; // in internal RAM
static uint32_t file_seed; // of what the file holds now
static bool has_keyboard;

static card_use_t card_use;
static atomic_bool card_stopping;
static SemaphoreHandle_t card_stopped;
static bool card_ok;
static double card_speed; // MB/s

static bool write_file(void)
{
    double speed;
    file_seed = esp_random();
    return file_write(block, file_seed, &speed);
}

bool cases_prepare(void)
{
    block = file_alloc_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    card_stopped = xSemaphoreCreateBinary();
    if (block == NULL || card_stopped == NULL) {
        printf("FAILED: no memory for the card's buffer\n");
        return false;
    }
    card_power_cycle(); // a reset in the middle of a write may have left it busy
    if (!card_mount(CARD_KHZ))
        return false;
    card_print();
    return file_check_room() && write_file();
}

// Whole files, until told to stop.
static void card_task(void *arg)
{
    const int64_t start = esp_timer_get_time();
    int files = 0;
    card_ok = true;
    while (card_ok && !card_stopping) {
        card_ok = card_use == CARD_READ ? file_compare(block, file_seed) : write_file();
        files += card_ok;
    }
    card_speed = (double)files * FILE_SIZE / (esp_timer_get_time() - start);
    xSemaphoreGive(card_stopped);
    vTaskDelete(NULL);
}

static bool start_case(const char *card, const char *bluetooth)
{
    card_use = strcmp(card, "read") == 0 ? CARD_READ : strcmp(card, "write") == 0 ? CARD_WRITE : CARD_IDLE;
    const bool search = strcmp(bluetooth, "search") == 0;
    if (!picture_restart())
        return false;
    video_begin_measure();
    if (!keyboard_begin_measure(search))
        return false;
    card_stopping = false;
    card_speed = 0;
    card_ok = true;
    if (card_use == CARD_IDLE)
        return true;
    if (xTaskCreatePinnedToCore(card_task, "card", CARD_STACK, NULL, CARD_PRIORITY, NULL, CORE) == pdPASS)
        return true;
    printf("FAILED: no memory for the card's task\n");
    card_use = CARD_IDLE;
    return false;
}

static bool stop_case(void)
{
    // First the measurements: the card's last file may go on after the Wi-Fi.
    const video_stats_t video = video_end_measure();
    const keyboard_stats_t keyboard = keyboard_end_measure();
    if (card_use != CARD_IDLE) {
        card_stopping = true;
        xSemaphoreTake(card_stopped, portMAX_DELAY);
    }
    printf("video: ");
    bool ok = picture_report(&video);
    if (has_keyboard)
        ok = keyboard_report(&keyboard) && ok;
    else
        printf("no keyboard; %d advertisements heard\n", keyboard.heard);
    printf("card: %.2f MB/s\n", card_speed);
    // What was written meanwhile is checked now.
    ok = card_ok && file_compare(block, file_seed) && ok;
    printf("internal RAM: %u bytes free, %u at the lowest so far\n",
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
           (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    return ok;
}

static bool set_keyboard(const char *state, int interval_us, int skips)
{
    if (!has_keyboard) {
        printf("FAILED: there is no keyboard\n");
        return false;
    }
    const bool asked = strcmp(state, "ask") == 0;
    const keyboard_setup_t setup = {.connected = asked || strcmp(state, "on") == 0, .asked = asked,
                                    .interval_us = interval_us, .skips = skips};
    return keyboard_set(&setup);
}

static void obey(int client, const char *line)
{
    char card[8], bluetooth[8], keyboard[8], answer[48];
    int interval_us, skips, share;
    if (sscanf(line, "START %7s %7s", card, bluetooth) == 2)
        snprintf(answer, sizeof(answer), "%s\n", start_case(card, bluetooth) ? "GO" : "FAILED");
    else if (sscanf(line, "KEYBOARD %7s %d %d", keyboard, &interval_us, &skips) == 3)
        snprintf(answer, sizeof(answer), "%s\n",
                 set_keyboard(keyboard, interval_us, skips) ? "GO" : "FAILED");
    else if (sscanf(line, "SHARE %d", &share) == 1)
        snprintf(answer, sizeof(answer), "%s\n", share_set(share) ? "GO" : "FAILED");
    else if (strcmp(line, "STOP") == 0) {
        const bool ok = stop_case();
        snprintf(answer, sizeof(answer), "DONE %s %.2f\n", ok ? "ok" : "failed", card_speed);
    } else if (strcmp(line, "END") == 0)
        snprintf(answer, sizeof(answer), "DONE %s\n", file_delete() ? "ok" : "failed");
    else
        snprintf(answer, sizeof(answer), "FAILED unknown command\n");
    if (send(client, answer, strlen(answer), 0) < 0)
        printf("the answer could not be sent: %s\n", strerror(errno));
}

static void serve(int client)
{
    char line[48];
    size_t length = 0;
    char c;
    while (recv(client, &c, 1, 0) == 1) {
        if (c == '\n') {
            line[length] = '\0';
            obey(client, line);
            length = 0;
        } else if (length < sizeof(line) - 1) {
            line[length++] = c;
        }
    }
}

static void commands_task(void *arg)
{
    const int listener = (int)(intptr_t)arg;
    while (true) {
        const int client = accept(listener, NULL, NULL);
        if (client < 0) {
            printf("FAILED: accepting a connection: %s\n", strerror(errno));
            vTaskDelete(NULL);
        }
        serve(client);
        close(client);
    }
}

bool cases_start(bool keyboard)
{
    has_keyboard = keyboard;
    const int listener = socket(AF_INET, SOCK_STREAM, 0);
    const struct sockaddr_in address = {
        .sin_family = AF_INET, .sin_port = htons(PORT), .sin_addr.s_addr = htonl(INADDR_ANY)};
    if (listener < 0 || bind(listener, (const struct sockaddr *)&address, sizeof(address)) != 0 ||
        listen(listener, 1) != 0) {
        printf("FAILED: listening on port %d: %s\n", PORT, strerror(errno));
        return false;
    }
    if (xTaskCreatePinnedToCore(commands_task, "commands", COMMANDS_STACK, (void *)(intptr_t)listener,
                                COMMANDS_PRIORITY, NULL, CORE) == pdPASS)
        return true;
    printf("FAILED: no memory for the commands' task\n");
    return false;
}
