#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "bootloader_random.h"
#include "driver.h"
#include "esp_app_desc.h"
#include "esp_cpu.h"
#include "esp_private/panic_internal.h"
#include "esp_private/panic_reason.h"
#include "esp_psram.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "hal/uart_ll.h"
#include "log.h"
#include "nano.h"
#include "platform.h"
#include "riscv/rvruntime-frames.h"

/* IDF has it (esp_system/fp_unwind.c), but in no header. */
uint32_t esp_fp_get_callers(uint32_t frame, void **callers, void **stacks, uint32_t depth);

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

/* What the serial port has received and still keeps, at most 128 bytes. */
size_t console_read(char *buf, size_t size)
{
    size_t arrived = uart_ll_get_rxfifo_len(&UART0);

    if (size > arrived)
        size = arrived;
    uart_ll_read_rxfifo(&UART0, (uint8_t *)buf, size);
    return size;
}

_Noreturn void platform_restart(void)
{
    esp_restart();
}

static void print(const char *text)
{
    console_write(text, strlen(text));
}

static void print_address(uintptr_t address)
{
    char text[16];

    snprintf(text, sizeof text, " 0x%08lx", (unsigned long)address);
    print(text);
}

/* Says which thread it was and the functions that led here, as addresses: scripts/nano.py turns
 * them into names, with the program that has this hash. */
static void print_functions(const RvExcFrame *fault)
{
    void *callers[32];
    uint32_t frame = (uint32_t)__builtin_frame_address(0);

    print("thread ");
    print(running_thread_name());
    print(", program ");
    print(esp_app_get_elf_sha256_str());
    print(", called from:\n");

    if (fault) {
        print_address(fault->mepc);
        if (fault->mcause == MCAUSE_ILLIGAL_INSTRUCTION_ACCESS) /* only ra knows where from */
            print_address(fault->ra - 1);
        frame = fault->s0;
    }
    /* These are return addresses. After a call that never returns, such as kernel_crash, that
     * is already the next function, so look one byte earlier, inside the call. */
    uint32_t count = esp_fp_get_callers(frame, callers, NULL, 32);
    for (uint32_t i = 0; i < count && callers[i]; i++)
        print_address((uintptr_t)callers[i] - 1);
    print("\n");
}

_Noreturn void platform_halt(void)
{
    static atomic_flag printed = ATOMIC_FLAG_INIT;

    if (!atomic_flag_test_and_set(&printed)) { /* printing may itself crash */
        print_functions(fault_registers);
        if (fault_registers) {
            panic_print_registers(fault_registers, esp_cpu_get_core_id());
            print("\n");
        }
    }
    threads_freeze();
    for (;;)
        ;
}
