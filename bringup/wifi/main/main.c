// Wi-Fi through the ESP32-C6: finds the network of network.txt, connects to it three times and then
// serves the speed test of ../pc.py ("make wifi"), which gives the result. The log has a RESULT line
// of its own only when something here fails.
#include <stdio.h>

#include "esp_heap_caps.h"
#include "net.h"
#include "server.h"
#include "table.h"

#define CONNECTIONS 3

static void print_free_ram(const char *when)
{
    printf("free internal RAM %s: %zu bytes\n", when, heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
}

// Stays connected after the last one.
static bool connect_in_a_row(void)
{
    for (int i = 1; i <= CONNECTIONS; i++) {
        if (i > 1 && !net_disconnect())
            return false;
        printf("connection %d of %d\n", i, CONNECTIONS);
        if (!net_connect())
            return false;
    }
    return true;
}

void app_main(void)
{
    print_free_ram("before the start");
    if (net_start()) {
        print_free_ram("after the start");
        if (net_scan() && connect_in_a_row() && table_make()) {
            print_free_ram("connected");
            server_run();
        }
    }
    printf("RESULT: failed\n");
}
