// Wi-Fi and Bluetooth through the ESP32-C6, the microSD card and the 960x540 video, all at the same
// time. The C6 and the card share one SDMMC controller. ../measure.py ("make together") says what
// runs when, and gives the result; the log has a RESULT line only when something here fails.
#include <stdio.h>

#include "cases.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "keyboard.h"
#include "link.h"
#include "net.h"
#include "picture.h"
#include "server.h"
#include "table.h"
#include "threads.h"

#define SERVER_PRIORITY 5
#define SERVER_STACK 4096
#define SERVER_CORE 0 // core 1 is the video's

static void print_free_ram(const char *when)
{
    printf("free internal RAM %s: %u bytes\n", when,
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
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
    if (!picture_start() || !cases_prepare()) {
        printf("RESULT: failed\n");
        return;
    }
    print_free_ram("with the video and the card");
#if CONFIG_TRY_ALONE
    const bool linked = link_start_c6();
#else
    const bool linked = link_start();
#endif
    if (!linked) {
        printf("RESULT: failed\n");
        return;
    }
#if CONFIG_TRY_ALONE
    const bool keyboard = false;
#else
    // Without one the rest is still worth measuring; measure.py then fails at the end.
    const bool keyboard = keyboard_connect();
#endif
    printf("KEYBOARD %s\n", keyboard ? "yes" : "none");
    print_free_ram("with Bluetooth");
    if (!net_start() || !net_connect() || !table_make() || !cases_start(keyboard) || !start_server()) {
        printf("RESULT: failed\n");
        return;
    }
    print_free_ram("with the Wi-Fi");
#if CONFIG_TRY_ALONE
    threads_print_free();
#endif
    if (keyboard)
        keyboard_follow();
}
