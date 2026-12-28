/* The Type-C cable, UART0, for the log, kshell and the PC link. The port holds only 128 bytes in
 * each direction, 0.4 ms at full speed, so an interrupt moves what arrives to a larger buffer, and
 * fills the port with the line or packet that is leaving. All of it works in a crash too, when no
 * interrupt comes any more. */
#include <stdint.h>

#include "esp_intr_alloc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/uart_ll.h"
#include "kernel.h"
#include "nano.h"
#include "platform.h"
#include "soc/interrupts.h"

#define RECEIVED_SIZE 4096 /* a power of 2 */
#define FULL_BYTES 64      /* the interrupt comes when the port has so many, */
#define QUIET_BITS 100     /* or some, and nothing more for so long: 10 bytes' time */
#define RECEIVE_INTERRUPTS (UART_INTR_RXFIFO_FULL | UART_INTR_RXFIFO_TOUT | UART_INTR_RXFIFO_OVF)
#define REFILL_BYTES 32     /* the interrupt comes when the port has fewer left to send: 0.1 ms */
#define STUCK_US 1000000    /* without a single byte sent */

/* Counts of bytes since the start; the place of one is its number % RECEIVED_SIZE. No lock, which
 * a crash could find taken: all that use them are on core 0 and mask its interrupts, and in a
 * crash only one core is left. */
static uint8_t received[RECEIVED_SIZE];
static uint32_t arrived, taken;

/* What console_send hasn't given to the port yet, and the thread that waits for that. Changed only
 * with the interrupts masked. */
static struct {
    const uint8_t *next;
    volatile size_t left;
    Thread *thread;
} sending;

/* With the interrupts masked. What doesn't fit is dropped: the PC link sends it again. */
static void empty_port(void)
{
    /* More came than the port holds, as after a long time with the interrupts masked. It then
     * receives nothing more until this. What it held is lost too. */
    if (uart_ll_get_intraw_mask(&UART0) & UART_INTR_RXFIFO_OVF) {
        uart_ll_rxfifo_rst(&UART0);
        uart_ll_clr_intsts_mask(&UART0, UART_INTR_RXFIFO_OVF);
    }
    for (uint32_t left = uart_ll_get_rxfifo_len(&UART0); left > 0; left--) {
        uint8_t byte;

        uart_ll_read_rxfifo(&UART0, &byte, 1);
        if (arrived - taken < RECEIVED_SIZE)
            received[arrived++ % RECEIVED_SIZE] = byte;
    }
}

/* With the interrupts masked. Returns how many bytes the port took. */
static size_t fill_port(const void *bytes, size_t size)
{
    size_t room = uart_ll_get_txfifo_len(&UART0);

    if (size > room)
        size = room;
    uart_ll_write_txfifo(&UART0, bytes, size);
    return size;
}

/* With the interrupts masked. */
static void send_more(void)
{
    size_t size = fill_port(sending.next, sending.left);

    sending.next += size;
    sending.left -= size;
}

static void port_needs_service(void *arg)
{
    bool all_sent = false;

    (void)arg;
    UBaseType_t before = portSET_INTERRUPT_MASK_FROM_ISR();
    empty_port();
    /* After it, or they would come again. An overflow since then is for the next time. */
    uart_ll_clr_intsts_mask(&UART0, UART_INTR_RXFIFO_FULL | UART_INTR_RXFIFO_TOUT);
    if (sending.left > 0) {
        send_more();
        all_sent = sending.left == 0;
        if (all_sent)
            uart_ll_disable_intr_mask(&UART0, UART_INTR_TXFIFO_EMPTY);
        uart_ll_clr_intsts_mask(&UART0, UART_INTR_TXFIFO_EMPTY); /* after filling, as above */
    }
    portCLEAR_INTERRUPT_MASK_FROM_ISR(before);
    if (all_sent)
        thread_wake(sending.thread);
}

void console_init(void)
{
    uart_ll_set_rxfifo_full_thr(&UART0, FULL_BYTES);
    uart_ll_set_rx_tout(&UART0, QUIET_BITS);
    uart_ll_set_txfifo_empty_thr(&UART0, REFILL_BYTES);
    uart_ll_clr_intsts_mask(&UART0, RECEIVE_INTERRUPTS);
    ESP_ERROR_CHECK(esp_intr_alloc(ETS_UART0_INTR_SOURCE, 0, port_needs_service, NULL, NULL));
    uart_ll_ena_intr_mask(&UART0, RECEIVE_INTERRUPTS);
}

void console_write(const char *text, size_t size)
{
    while (size > 0) {
        /* No thread may use the room that this one has just seen. Both cores never write at
         * once: the kernel's threads are all on one. */
        UBaseType_t before = portSET_INTERRUPT_MASK_FROM_ISR();
        size_t piece = fill_port(text, size);
        portCLEAR_INTERRUPT_MASK_FROM_ISR(before);
        text += piece;
        size -= piece;
    }
}

size_t console_read(char *buf, size_t size)
{
    size_t count = 0;

    UBaseType_t before = portSET_INTERRUPT_MASK_FROM_ISR();
    empty_port(); /* what the interrupt hasn't moved yet, or never will, in a crash */
    while (count < size && taken != arrived)
        buf[count++] = (char)received[taken++ % RECEIVED_SIZE];
    portCLEAR_INTERRUPT_MASK_FROM_ISR(before);
    return count;
}

size_t link_read(void *buf, size_t size)
{
    return console_read(buf, size);
}

/* False in a crash, before the threads start, and in IDF's own tasks. */
static bool can_sleep(void)
{
    return !threads_frozen() && xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED &&
           thread_self();
}

/* Until the port has the last byte: what is written next goes behind it. */
static void wait_until_sent(void)
{
    size_t left = sending.left;
    uint64_t moved_us = time_now_us();

    while (sending.left > 0) {
        thread_sleep(STUCK_US / 1000); /* others may wake this thread too */
        if (sending.left != left) {
            left = sending.left;
            moved_us = time_now_us();
        } else if (time_now_us() - moved_us >= STUCK_US) {
            /* Or the lock of the cable would stay taken for ever, in silence. */
            kernel_crash("the cable stopped sending");
        }
    }
}

void console_send(const char *text, size_t size)
{
    if (!can_sleep()) {
        console_write(text, size);
        return;
    }

    UBaseType_t before = portSET_INTERRUPT_MASK_FROM_ISR();
    sending.next = (const uint8_t *)text;
    sending.left = size;
    sending.thread = thread_self();
    send_more();
    bool wait = sending.left > 0;
    if (wait)
        uart_ll_ena_intr_mask(&UART0, UART_INTR_TXFIFO_EMPTY);
    portCLEAR_INTERRUPT_MASK_FROM_ISR(before);

    if (wait) {
        wait_until_sent();
        /* The wait may have used up a wake that was for the caller. One too many does no harm. */
        thread_wake(thread_self());
    }
}

void link_write(const void *bytes, size_t size)
{
    console_send(bytes, size);
}
