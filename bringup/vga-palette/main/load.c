#include "load.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define LOAD_CORE 0
#define BLOCK_SIZE (1024 * 1024) // well past the L2 cache
#define CACHE_LINE 64
#define CHUNK_SIZE 4096 // small, so that a limited load is even within a buffer's time
#define RUN_US 100000 // between pauses

static uint8_t *from, *to;
static TaskHandle_t task;
static SemaphoreHandle_t stopped;
static volatile bool running;
static volatile int limit; // MB/s

// Written by the task while it runs, read after it stopped.
static uint64_t copied;
static int64_t elapsed;

static void copy_task(void *arg)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        copied = 0;
        const double chunk_us = (double)CHUNK_SIZE / limit;
        int64_t start = esp_timer_get_time(), last_pause = start;
        double due = start;
        while (running) {
            int64_t now = esp_timer_get_time();
            if (now < due)
                continue;
            // Counted from now when late: catching up would be a burst over the limit.
            due = (now - due > chunk_us ? now : due) + chunk_us;
            size_t offset = copied % BLOCK_SIZE;
            memcpy(to + offset, from + offset, CHUNK_SIZE);
            copied += CHUNK_SIZE;
            // The idle task has to run now and then, or the watchdog complains.
            if (esp_timer_get_time() - last_pause >= RUN_US) {
                vTaskDelay(1);
                last_pause = esp_timer_get_time();
            }
        }
        elapsed = esp_timer_get_time() - start;
        xSemaphoreGive(stopped);
    }
}

bool load_init(void)
{
    from = heap_caps_aligned_alloc(CACHE_LINE, BLOCK_SIZE, MALLOC_CAP_SPIRAM);
    to = heap_caps_aligned_alloc(CACHE_LINE, BLOCK_SIZE, MALLOC_CAP_SPIRAM);
    stopped = xSemaphoreCreateBinary();
    if (!from || !to || !stopped ||
        xTaskCreatePinnedToCore(copy_task, "load", 3072, NULL, 1, &task, LOAD_CORE) != pdPASS) {
        printf("FAILED: no memory for the load\n");
        return false;
    }
    memset(from, 0x5A, BLOCK_SIZE);
    return true;
}

void load_start(int max_mb_per_s)
{
    limit = max_mb_per_s;
    running = true;
    xTaskNotifyGive(task);
}

double load_stop(void)
{
    running = false;
    xSemaphoreTake(stopped, portMAX_DELAY);
    return (double)copied / elapsed; // bytes per microsecond
}
