// Sends and receives numbered blocks through UART0 at the speeds pc.py asks for, and reports
// what arrived. UART0 is also the console: nothing may print while a run is going on.
//
// At 115200 the PC sends "RUN <baud> <to-pc|to-board|both> <seconds>" and the board answers "GO".
// Both change speed, wait SETTLE_MS, send for that time, and are back at 115200 END_MS later,
// by the clock, whatever arrived. Then the board prints a line of counts.
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "driver/uart.h"
#include "driver/uart_vfs.h"
#include "esp_err.h"
#include "esp_rom_crc.h"
#include "esp_rom_serial_output.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "block.h"

#define PORT UART_NUM_0
#define TX_GPIO 37
#define RX_GPIO 38
#define CONSOLE_BAUD 115200
#define MAX_BAUD 5000000

#define RX_BUFFER (64 * 1024)
// None: with one, uart_write_bytes() spins while it is full instead of sleeping, and the task
// watchdog prints its report in the middle of the blocks (IDF 6.1.1, uart_tx_all()).
#define TX_BUFFER 0
#define EVENT_COUNT 512 // the driver sends one for each 120 bytes, and the receiver empties it

// The same in pc.py.
#define SETTLE_MS 100
#define END_MS 1000
// The PC notices the end a little later than we do.
#define REPORT_DELAY_MS 200

#define TEST_CORE 0 // core 1 will be the video's
#define RECEIVER_PRIORITY 11
#define SENDER_PRIORITY 10

typedef struct {
    int baud;
    int seconds;
    bool to_pc;
    int64_t send_from_us;
    int64_t send_until_us;
    int64_t end_us;
    TaskHandle_t waiting; // told when each task is done
} run_t;

static QueueHandle_t events;
static run_t run;
static checker_t checker;
static uint32_t sent;
static uint32_t fifo_overflows, buffer_fulls, frame_errors;

static void start_uart(void)
{
    const uart_config_t config = {
        .baud_rate = CONSOLE_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_PLL_F80M,
    };
    // Configuring throws away what the hardware hasn't sent yet: the end of the boot log.
    fflush(stdout);
    esp_rom_output_tx_wait_idle(PORT);
    ESP_ERROR_CHECK(uart_param_config(PORT, &config));
    ESP_ERROR_CHECK(
        uart_set_pin(PORT, TX_GPIO, RX_GPIO, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    ESP_ERROR_CHECK(uart_driver_install(PORT, RX_BUFFER, TX_BUFFER, EVENT_COUNT, &events, 0));
    uart_vfs_dev_use_driver(PORT);
}

static void sleep_until(int64_t us)
{
    const int64_t left_ms = (us - esp_timer_get_time()) / 1000;
    if (left_ms > 0)
        vTaskDelay(pdMS_TO_TICKS(left_ms) + 1);
}

static void sender_task(void *arg)
{
    static block_t block;
    sleep_until(run.send_from_us);
    while (esp_timer_get_time() < run.send_until_us) {
        block_make(&block, sent);
        uart_write_bytes(PORT, &block, sizeof(block)); // waits for room
        sent++;
    }
    xTaskNotifyGive(run.waiting);
    vTaskDelete(NULL);
}

static void count_events(void)
{
    uart_event_t event;
    while (xQueueReceive(events, &event, 0)) {
        if (event.type == UART_FIFO_OVF)
            fifo_overflows++;
        else if (event.type == UART_BUFFER_FULL)
            buffer_fulls++;
        else if (event.type == UART_FRAME_ERR)
            frame_errors++;
    }
}

static void receiver_task(void *arg)
{
    while (esp_timer_get_time() < run.end_us) {
        size_t size;
        uint8_t *space = checker_space(&checker, &size);
        const int got = uart_read_bytes(PORT, space, size, pdMS_TO_TICKS(10));
        if (got > 0)
            checker_added(&checker, got);
        count_events();
    }
    checker_finish(&checker);
    xTaskNotifyGive(run.waiting);
    vTaskDelete(NULL);
}

static void start_task(TaskFunction_t task, const char *name, int priority)
{
    if (xTaskCreatePinnedToCore(task, name, 4096, NULL, priority, NULL, TEST_CORE) != pdPASS)
        abort();
}

static void set_baud(int baud)
{
    fflush(stdout);
    ESP_ERROR_CHECK(uart_wait_tx_done(PORT, portMAX_DELAY));
    ESP_ERROR_CHECK(uart_set_baudrate(PORT, baud));
}

static void do_run(void)
{
    checker_start(&checker);
    sent = fifo_overflows = buffer_fulls = frame_errors = 0;
    xQueueReset(events);
    run.waiting = xTaskGetCurrentTaskHandle();

    set_baud(run.baud);
    uint32_t real_baud;
    ESP_ERROR_CHECK(uart_get_baudrate(PORT, &real_baud));
    run.send_from_us = esp_timer_get_time() + SETTLE_MS * 1000;
    run.send_until_us = run.send_from_us + run.seconds * 1000000LL;
    run.end_us = run.send_until_us + END_MS * 1000;

    start_task(receiver_task, "receiver", RECEIVER_PRIORITY);
    if (run.to_pc)
        start_task(sender_task, "sender", SENDER_PRIORITY);
    for (int left = run.to_pc ? 2 : 1; left > 0; left--)
        ulTaskNotifyTake(pdFALSE, portMAX_DELAY);

    set_baud(CONSOLE_BAUD);
    vTaskDelay(pdMS_TO_TICKS(REPORT_DELAY_MS));
    uart_flush_input(PORT);
    printf("COUNTS baud=%" PRIu32 " sent=%" PRIu32 " good=%" PRIu32 " missing=%" PRIu32
           " repeated=%" PRIu32 " bad_crc=%" PRIu32 " skipped=%" PRIu32 " fifo_overflow=%" PRIu32
           " buffer_full=%" PRIu32 " frame_error=%" PRIu32 "\n",
           real_baud, sent, checker.good, checker.missing, checker.repeated, checker.bad_crc,
           checker.skipped, fifo_overflows, buffer_fulls, frame_errors);
}

static void read_line(char *line, size_t size)
{
    size_t length = 0;
    for (;;) {
        char c;
        if (uart_read_bytes(PORT, &c, 1, portMAX_DELAY) != 1)
            continue;
        if (c == '\n')
            break;
        if (length < size - 1)
            line[length++] = c;
    }
    line[length] = '\0';
}

static bool parse_run(const char *line)
{
    char direction[10];
    if (sscanf(line, "RUN %d %9s %d", &run.baud, direction, &run.seconds) != 3)
        return false;
    run.to_pc = strcmp(direction, "to-board") != 0;
    const bool known = !run.to_pc || !strcmp(direction, "to-pc") || !strcmp(direction, "both");
    return known && run.baud >= CONSOLE_BAUD && run.baud <= MAX_BAUD && run.seconds > 0 &&
           run.seconds <= 60;
}

void app_main(void)
{
    start_uart();
    // pc.py compares it with its own: both sides must mean the same by CRC32.
    printf("READY crc=%08" PRIx32 "\n",
           esp_rom_crc32_le(0, (const uint8_t *)"123456789", 9));
    for (;;) {
        char line[64];
        read_line(line, sizeof(line));
        if (parse_run(line)) {
            printf("GO\n");
            do_run();
        } else {
            printf("FAILED: not a command: \"%s\"\n", line);
        }
    }
}
