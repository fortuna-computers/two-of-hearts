#include "server.h"

#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "table.h"

#define COMMAND_PORT 5000
#define DATA_PORT 5001

// A dead connection must be an error, never a hang.
#define DATA_TIMEOUT_S 10
// Between two commands. After it the connection is dropped and a new one accepted.
#define COMMAND_TIMEOUT_S 30

#define MAX_RUN_S 60

// Core 1 will be the video's.
#define NETWORK_CORE 0
#define DATA_PRIORITY 5
#define DATA_STACK 4096

typedef struct {
    int socket;
    int seconds;
    TaskHandle_t waiting; // told when the task ends
    uint64_t bytes;
    uint64_t wrong; // only the receiver's
    int error;      // an errno, or 0
} transfer_t;

static void send_task(void *arg)
{
    transfer_t *transfer = arg;
    const int64_t end = esp_timer_get_time() + transfer->seconds * 1000000LL;
    while (esp_timer_get_time() < end) {
        const ssize_t sent = send(transfer->socket, table_at(transfer->bytes), TABLE_PIECE, 0);
        if (sent < 0) {
            transfer->error = errno;
            break;
        }
        transfer->bytes += sent;
    }
    shutdown(transfer->socket, SHUT_WR);
    xTaskNotifyGive(transfer->waiting);
    vTaskDelete(NULL);
}

static void receive_task(void *arg)
{
    static uint8_t buffer[TABLE_PIECE];
    transfer_t *transfer = arg;
    ssize_t got;
    while ((got = recv(transfer->socket, buffer, sizeof(buffer), 0)) > 0) {
        transfer->wrong += table_wrong(transfer->bytes, buffer, got);
        transfer->bytes += got;
    }
    if (got < 0)
        transfer->error = errno;
    xTaskNotifyGive(transfer->waiting);
    vTaskDelete(NULL);
}

static bool set_timeouts(int socket, int seconds)
{
    const struct timeval timeout = {.tv_sec = seconds};
    return setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == 0 &&
           setsockopt(socket, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) == 0;
}

static int listen_on(int port)
{
    const int listener = socket(AF_INET, SOCK_STREAM, 0);
    const int yes = 1;
    const struct sockaddr_in address = {
        .sin_family = AF_INET, .sin_port = htons(port), .sin_addr.s_addr = htonl(INADDR_ANY)};
    if (listener < 0 || setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes)) != 0 ||
        bind(listener, (const struct sockaddr *)&address, sizeof(address)) != 0 ||
        listen(listener, 1) != 0) {
        printf("FAILED: listening on port %d: %s\n", port, strerror(errno));
        return -1;
    }
    return listener;
}

// Also shows it in the log.
static void answer(int client, const char *line)
{
    printf("%s\n", line);
    char text[96];
    const int length = snprintf(text, sizeof(text), "%s\n", line);
    if (send(client, text, length, 0) != length)
        printf("the answer could not be sent: %s\n", strerror(errno));
}

static void answer_failed(int client, const char *what, int error)
{
    char line[80];
    snprintf(line, sizeof(line), "FAILED %s: %s", what, strerror(error));
    answer(client, line);
}

static bool start_task(TaskFunction_t task, const char *name, transfer_t *transfer)
{
    return xTaskCreatePinnedToCore(task, name, DATA_STACK, transfer, DATA_PRIORITY, NULL,
                                   NETWORK_CORE) == pdPASS;
}

static void transfer_data(int client, int data, bool sends, bool receives, int seconds)
{
    transfer_t sender = {.socket = data, .seconds = seconds, .waiting = xTaskGetCurrentTaskHandle()};
    transfer_t receiver = sender;
    int running = 0;
    bool started = true;
    if (receives) {
        started = start_task(receive_task, "receive", &receiver);
        running += started;
    }
    if (sends && started) {
        started = start_task(send_task, "send", &sender);
        running += started;
    }
    if (!started)
        shutdown(data, SHUT_RDWR); // ends the task that did start
    while (running > 0)
        running -= ulTaskNotifyTake(pdFALSE, portMAX_DELAY) > 0;

    if (!started) {
        answer_failed(client, "starting a task", ENOMEM);
    } else if (sender.error != 0) {
        answer_failed(client, "sending", sender.error);
    } else if (receiver.error != 0) {
        answer_failed(client, "receiving", receiver.error);
    } else {
        char line[80];
        snprintf(line, sizeof(line), "DONE %" PRIu64 " %" PRIu64 " %" PRIu64, sender.bytes,
                 receiver.bytes, receiver.wrong);
        answer(client, line);
    }
}

static void run(int client, int data_listener, const char *direction, int seconds)
{
    const bool both = strcmp(direction, "both") == 0;
    const bool sends = both || strcmp(direction, "send") == 0;
    const bool receives = both || strcmp(direction, "receive") == 0;
    if (!(sends || receives) || seconds < 1 || seconds > MAX_RUN_S) {
        answer(client, "FAILED RUN needs send, receive or both, and 1 to 60 seconds");
        return;
    }
    answer(client, "GO");
    const int data = accept(data_listener, NULL, NULL);
    if (data < 0) {
        answer_failed(client, "waiting for the data connection", errno);
        return;
    }
    if (set_timeouts(data, DATA_TIMEOUT_S))
        transfer_data(client, data, sends, receives, seconds);
    else
        answer_failed(client, "setting the timeouts", errno);
    close(data);
}

static void obey(int client, int data_listener, const char *line)
{
    char direction[8];
    int seconds;
    if (strcmp(line, "TABLE") == 0) {
        char text[32];
        snprintf(text, sizeof(text), "TABLE %08" PRIx32, table_crc());
        answer(client, text);
    } else if (sscanf(line, "RUN %7s %d", direction, &seconds) == 2) {
        run(client, data_listener, direction, seconds);
    } else {
        answer(client, "FAILED unknown command");
    }
}

// Reads commands until the PC closes the connection or says nothing for too long.
static void serve(int client, int data_listener)
{
    char line[64];
    size_t length = 0;
    char c;
    while (recv(client, &c, 1, 0) == 1) {
        if (c == '\n') {
            line[length] = '\0';
            obey(client, data_listener, line);
            length = 0;
        } else if (length < sizeof(line) - 1) {
            line[length++] = c;
        } else {
            answer(client, "FAILED the line is too long");
            return;
        }
    }
}

void server_run(void)
{
    const int commands = listen_on(COMMAND_PORT);
    const int data = listen_on(DATA_PORT);
    if (commands < 0 || data < 0 || !set_timeouts(data, DATA_TIMEOUT_S))
        return;
    printf("READY\n");
    while (true) {
        const int client = accept(commands, NULL, NULL);
        if (client < 0) {
            printf("FAILED: accepting a connection: %s\n", strerror(errno));
            return;
        }
        if (set_timeouts(client, COMMAND_TIMEOUT_S))
            serve(client, data);
        close(client);
    }
}
