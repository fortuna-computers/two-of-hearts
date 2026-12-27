/* The Type-C cable, UART0, for the log, kshell and the PC link, without the driver `uart`. The port
 * keeps only 128 bytes that nobody has read, 0.4 ms at full speed, so an interrupt moves them to a
 * larger buffer. All of it works in a crash too, when no interrupt comes any more. */
#include <stdint.h>

#include "esp_intr_alloc.h"
#include "freertos/FreeRTOS.h"
#include "hal/uart_ll.h"
#include "nano.h"
#include "platform.h"
#include "soc/interrupts.h"

#define RECEIVED_SIZE 4096 /* a power of 2 */
#define FULL_BYTES 64      /* the interrupt comes when the port has so many, */
#define QUIET_BITS 100     /* or some, and nothing more for so long: 10 bytes' time */
#define RECEIVE_INTERRUPTS (UART_INTR_RXFIFO_FULL | UART_INTR_RXFIFO_TOUT | UART_INTR_RXFIFO_OVF)

/* Counts of bytes since the start; the place of one is its number % RECEIVED_SIZE. No lock, which
 * a crash could find taken: all that use them are on core 0 and mask its interrupts, and in a
 * crash only one core is left. */
static uint8_t received[RECEIVED_SIZE];
static uint32_t arrived, taken;
static intr_handle_t interrupt;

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

static void bytes_arrived(void *arg)
{
    (void)arg;
    UBaseType_t before = portSET_INTERRUPT_MASK_FROM_ISR();
    empty_port();
    /* After it, or they would come again. An overflow since then is for the next time. */
    uart_ll_clr_intsts_mask(&UART0, UART_INTR_RXFIFO_FULL | UART_INTR_RXFIFO_TOUT);
    portCLEAR_INTERRUPT_MASK_FROM_ISR(before);
}

void console_receive_on(void)
{
    uart_ll_set_rxfifo_full_thr(&UART0, FULL_BYTES);
    uart_ll_set_rx_tout(&UART0, QUIET_BITS);
    uart_ll_clr_intsts_mask(&UART0, RECEIVE_INTERRUPTS);
    ESP_ERROR_CHECK(esp_intr_alloc(ETS_UART0_INTR_SOURCE, 0, bytes_arrived, NULL, &interrupt));
    uart_ll_ena_intr_mask(&UART0, RECEIVE_INTERRUPTS);
}

void console_receive_off(void)
{
    uart_ll_disable_intr_mask(&UART0, RECEIVE_INTERRUPTS);
    ESP_ERROR_CHECK(esp_intr_free(interrupt));
}

void console_write(const char *text, size_t size)
{
    while (size > 0) {
        /* No thread may use the room that this one has just seen. Both cores never write at
         * once: the kernel's threads are all on one. */
        UBaseType_t before = portSET_INTERRUPT_MASK_FROM_ISR();
        size_t piece = uart_ll_get_txfifo_len(&UART0);
        if (piece > size)
            piece = size;
        uart_ll_write_txfifo(&UART0, (const uint8_t *)text, piece);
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

void link_write(const void *bytes, size_t size)
{
    console_write(bytes, size);
}
