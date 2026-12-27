#include "control.h"

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "net.h"

#define CONTROL_PORT 5002
#define COMMAND_TIMEOUT_S 10

#define BOOT_GPIO GPIO_NUM_35
#define PRESS_TIMEOUT_MS 30000
#define POLL_MS 10

// For the last packets of a closed connection.
#define GOODBYE_MS 500

#define MAX_LEAK 1024

static int listen_for_commands(void)
{
    const int listener = socket(AF_INET, SOCK_STREAM, 0);
    const struct sockaddr_in address = {.sin_family = AF_INET,
                                        .sin_port = htons(CONTROL_PORT),
                                        .sin_addr.s_addr = htonl(INADDR_ANY)};
    if (listener < 0 || bind(listener, (const struct sockaddr *)&address, sizeof(address)) != 0 ||
        listen(listener, 1) != 0) {
        printf("FAILED: listening on port %d: %s\n", CONTROL_PORT, strerror(errno));
        return -1;
    }
    return listener;
}

// Reads one line, without its end.
static bool read_line(int client, char *line, size_t size)
{
    const struct timeval timeout = {.tv_sec = COMMAND_TIMEOUT_S};
    if (setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) != 0)
        return false;
    for (size_t length = 0; length < size; length++) {
        if (recv(client, &line[length], 1, 0) != 1)
            return false;
        if (line[length] == '\n') {
            line[length] = '\0';
            return true;
        }
    }
    return false;
}

static bool wait_for_level(int level)
{
    const int64_t end = esp_timer_get_time() + PRESS_TIMEOUT_MS * 1000LL;
    while (gpio_get_level(BOOT_GPIO) != level) {
        if (esp_timer_get_time() > end)
            return false;
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    }
    return true;
}

static bool check_boot(void)
{
    const gpio_config_t config = {
        .pin_bit_mask = BIT64(BOOT_GPIO), .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE};
    if (gpio_config(&config) != ESP_OK) {
        printf("FAILED: making GPIO %d an input\n", BOOT_GPIO);
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    if (gpio_get_level(BOOT_GPIO) == 0) {
        printf("FAILED: GPIO %d is low with nobody pressing BOOT\n", BOOT_GPIO);
        return false;
    }
    printf("PRESS BOOT\n");
    if (!wait_for_level(0) || !wait_for_level(1)) {
        printf("FAILED: BOOT wasn't pressed and released within %d s\n", PRESS_TIMEOUT_MS / 1000);
        return false;
    }
    printf("BOOT works\n");
    return true;
}

// Compares with the first stop, so that what is only allocated once doesn't count.
static bool check_ram(void)
{
    static size_t after_first_stop;
    const size_t free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    printf("free internal RAM after the stop: %zu bytes\n", free);
    if (after_first_stop == 0)
        after_first_stop = free;
    if (free + MAX_LEAK < after_first_stop) {
        printf("FAILED: %zu bytes less than after the first stop\n", after_first_stop - free);
        return false;
    }
    return true;
}

static bool restart_net(bool with_boot)
{
    return net_stop() && check_ram() && (!with_boot || check_boot()) && net_start() &&
           net_wait_link();
}

// False only if Ethernet didn't come back.
static bool obey(int client)
{
    char line[16];
    const bool read = read_line(client, line, sizeof(line));
    const bool stop = read && strcmp(line, "STOP") == 0;
    const bool known = stop || (read && strcmp(line, "RESTART") == 0);
    const char *answer = known ? "OK\n" : "FAILED unknown command\n";
    if (send(client, answer, strlen(answer), 0) < 0)
        printf("the answer could not be sent: %s\n", strerror(errno));
    close(client);
    if (!known)
        return true;
    vTaskDelay(pdMS_TO_TICKS(GOODBYE_MS));
    return restart_net(stop);
}

void control_run(void)
{
    const int listener = listen_for_commands();
    if (listener < 0)
        return;
    while (true) {
        const int client = accept(listener, NULL, NULL);
        if (client < 0) {
            printf("FAILED: accepting a connection: %s\n", strerror(errno));
            return;
        }
        if (!obey(client))
            return;
    }
}
