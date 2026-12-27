// Ethernet at full speed together with the 960x540 video, to see whether they disturb each other.
// ../measure.py ("make eth-video") says what runs when, and gives the result; the log has a RESULT
// line only when something here fails.
#include <stdio.h>

#include "cases.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "net.h"
#include "picture.h"
#include "server.h"
#include "table.h"

#define SERVER_PRIORITY 5
#define SERVER_STACK 4096
#define SERVER_CORE 0 // core 1 is the video's

static void print_free_ram(const char *when)
{
    printf("free internal RAM %s: %zu bytes\n", when,
           heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
}

static void server_task(void *arg)
{
    server_run();
    printf("RESULT: failed\n");
    vTaskDelete(NULL);
}

static bool start_server(void)
{
    if (xTaskCreatePinnedToCore(server_task, "server", SERVER_STACK, NULL, SERVER_PRIORITY, NULL,
                                SERVER_CORE) == pdPASS)
        return true;
    printf("FAILED: no memory for the server's task\n");
    return false;
}

void app_main(void)
{
    print_free_ram("at the start");
    if (picture_start()) {
        print_free_ram("with the video");
        if (net_start() && net_wait_link() && table_make() && start_server()) {
            print_free_ram("with Ethernet");
            cases_run();
        }
    }
    printf("RESULT: failed\n");
}
