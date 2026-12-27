/* What arrives over the cable: the interrupt keeps it, and an overflow of the port doesn't stop it for
 * good. The chip joins the output to the input, so nobody needs to type; the PC sees it too. */
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "hal/uart_ll.h"
#include "kernel.h"
#include "platform.h"
#include "test.h"

#define MANY 3000 /* more than the port holds, less than the 4 KB */

static char sent[MANY], got[2 * MANY];

/* CHECK prints, so only when the output is alone again. */
static void set_joined(bool joined)
{
    while (!uart_ll_is_tx_idle(&UART0))
        ;
    uart_ll_set_loop_back(&UART0, joined);
}

/* All that arrives in 20 ms. */
static size_t read_all(void)
{
    size_t size = 0;

    for (int i = 0; i < 20; i++) {
        size += console_read(got + size, sizeof got - size);
        thread_sleep(1);
    }
    return size;
}

void kernel_main(void)
{
    for (size_t i = 0; i < MANY; i++)
        sent[i] = i == MANY - 1 ? '\n' : (char)('a' + i % 23);

    read_all();
    set_joined(true);
    console_write(sent, MANY);
    thread_sleep(2);
    size_t size = read_all();
    set_joined(false);
    CHECK(size == MANY && memcmp(got, sent, MANY) == 0);

    set_joined(true);
    UBaseType_t before = portSET_INTERRUPT_MASK_FROM_ISR();
    console_write(sent + MANY - 500, 500);
    portCLEAR_INTERRUPT_MASK_FROM_ISR(before);
    size_t kept = read_all();
    console_write("again\n", 6);
    size = read_all();
    set_joined(false);
    CHECK(kept < 500);
    CHECK(size == 6 && memcmp(got, "again\n", 6) == 0);
    test_end();
}
