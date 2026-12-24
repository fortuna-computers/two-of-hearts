#include "load.h"

#include <stdint.h>
#include <stdio.h>

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define LOAD_CORE 0
#define RUN_US 100000 // between pauses

static TaskHandle_t task;
static SemaphoreHandle_t stopped;
static volatile bool running;

// Written before the task is woken.
static load_operation_t operation;
static int piece_w, piece_h;
static int limit; // MB/s

// Written by the task while it runs, read after it stopped.
static uint64_t done;
static int64_t elapsed;
static bool failed;

static int smaller(int a, int b)
{
    return a < b ? a : b;
}

static rect_t next_piece(rect_t piece)
{
    piece.x += piece_w;
    if (piece.x >= SCREEN_W) {
        piece.x = 0;
        piece.y += piece_h;
        if (piece.y >= SCREEN_H)
            piece.y = 0;
    }
    piece.w = smaller(piece_w, SCREEN_W - piece.x);
    piece.h = smaller(piece_h, SCREEN_H - piece.y);
    return piece;
}

static void run(void)
{
    done = 0;
    failed = false;
    rect_t piece = {0, 0, piece_w, piece_h};
    int64_t start = esp_timer_get_time(), last_pause = start;
    double due = start;
    while (running && !failed) {
        int64_t now = esp_timer_get_time();
        if (now < due)
            continue;
        const int size = piece.w * piece.h;
        const double piece_us = (double)size / limit;
        // Counted from now when late: catching up would be a burst over the limit.
        due = (now - due > piece_us ? now : due) + piece_us;
        failed = !operation(piece);
        done += size;
        piece = next_piece(piece);
        // The idle task has to run now and then, or the watchdog complains.
        if (esp_timer_get_time() - last_pause >= RUN_US) {
            vTaskDelay(1);
            last_pause = esp_timer_get_time();
        }
    }
    elapsed = esp_timer_get_time() - start;
}

static void load_task(void *arg)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        run();
        xSemaphoreGive(stopped);
    }
}

bool load_init(void)
{
    stopped = xSemaphoreCreateBinary();
    if (!stopped ||
        xTaskCreatePinnedToCore(load_task, "load", 4096, NULL, 1, &task, LOAD_CORE) != pdPASS) {
        printf("FAILED: no memory for the load\n");
        return false;
    }
    return true;
}

void load_start(load_operation_t new_operation, int new_piece_w, int new_piece_h, int max_mb_per_s)
{
    operation = new_operation;
    piece_w = new_piece_w;
    piece_h = new_piece_h;
    limit = max_mb_per_s;
    running = true;
    xTaskNotifyGive(task);
}

bool load_stop(double *mb_per_s)
{
    running = false;
    xSemaphoreTake(stopped, portMAX_DELAY);
    *mb_per_s = (double)done / elapsed; // bytes per microsecond
    return !failed;
}
