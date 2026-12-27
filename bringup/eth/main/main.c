// Ethernet alone, over a cable straight to the Raspberry Pi: starts it, waits for the link and then
// serves the speed test of ../measure.py ("make eth"), which gives the result. The log has a RESULT line
// of its own only when something here fails.
#include <stdio.h>

#include "control.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "net.h"
#include "server.h"
#include "table.h"

#define SERVER_PRIORITY 5
#define SERVER_STACK 4096
#define SERVER_CORE 0 // core 1 will be the video's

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
    print_free_ram("before the start");
    if (net_start()) {
        print_free_ram("after the start");
        if (net_wait_link() && table_make() && start_server())
            control_run();
    }
    printf("RESULT: failed\n");
}
