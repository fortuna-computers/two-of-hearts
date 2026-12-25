#include <stdbool.h>

#include "bootloader_random.h"
#include "driver.h"
#include "esp_cpu.h"
#include "esp_psram.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "hal/uart_ll.h"
#include "log.h"
#include "nano.h"
#include "platform.h"

/* IDF has it (esp_system/panic.c), but in no header. */
void esp_panic_handler_disable_timg_wdts(void);

void nano_init(void)
{
    /* Without this source of noise the numbers are only pseudo-random. It stays on: it uses
     * the ADC, which nothing else needs. */
    bootloader_random_enable();
    log_init();
    drivers_init();
    log_info("platform", "Nano, %u MB", (unsigned)(esp_psram_get_size() / (1024 * 1024)));
}

uint64_t time_now_us(void)
{
    return (uint64_t)esp_timer_get_time();
}

void random_bytes(void *buf, size_t size)
{
    esp_fill_random(buf, size);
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

_Noreturn void platform_restart(void)
{
    esp_restart();
}

_Noreturn void platform_halt(void)
{
    (void)portSET_INTERRUPT_MASK_FROM_ISR();
    esp_cpu_stall(!esp_cpu_get_core_id());
    esp_panic_handler_disable_timg_wdts(); /* or the interrupts' watchdog would restart it */
    for (;;)
        ;
}
