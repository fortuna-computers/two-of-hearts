#include <stdio.h>
#include <string.h>

#include "bootloader_random.h"
#include "driver.h"
#include "esp_app_desc.h"
#include "esp_cpu.h"
#include "esp_private/hw_stack_guard.h"
#include "esp_private/panic_internal.h"
#include "esp_private/panic_reason.h"
#include "esp_private/system_internal.h"
#include "esp_psram.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "hal/uart_ll.h"
#include "kernel.h"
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
    button_init();
    log_info("platform", "Nano, %u MB", (unsigned)(esp_psram_get_size() / (1024 * 1024)));
    rom_partition_find();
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

size_t link_read(void *buf, size_t size)
{
    return console_read(buf, size);
}

void link_write(const void *bytes, size_t size)
{
    console_write(bytes, size);
}

_Noreturn void platform_restart(void)
{
    /* After a crash, without what other parts of IDF want to do first, since that may wait for a
     * lock. This is how IDF itself restarts after a crash, with a watchdog in case it hangs. */
    if (threads_frozen())
        esp_restart_noos();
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

/* Silent until somebody at the PC presses a key: perhaps nobody is there. */
static _Noreturn void run_kshell(void)
{
    char key;

    while (console_read(&key, 1) == 1) /* what came before the crash */
        ;
    print("press a key for kshell\n");
    while (console_read(&key, 1) == 0)
        ;
    kshell_crashed();
    for (;;)
        ;
}

/* Little may be left of the crashed thread's stack, or nothing. */
static _Noreturn void run_kshell_on_new_stack(void)
{
    static _Alignas(16) char stack[16 * 1024];

    esp_hw_stack_guard_monitor_stop(); /* it knows only the thread's stack */
    /* The zeros end the list of functions, if kshell crashes too. */
    __asm__ volatile("mv sp, %0\n"
                     "li s0, 0\n"
                     "li ra, 0\n"
                     "jr %1"
                     : : "r"(stack + sizeof stack), "r"(run_kshell));
    __builtin_unreachable();
}

static void print_report(void)
{
    print_functions(fault_registers);
    if (fault_registers) {
        panic_print_registers(fault_registers, esp_cpu_get_core_id());
        print("\n");
    }
}

_Noreturn void platform_halt(void)
{
    static enum { NOTHING_YET, PRINTING, IN_KSHELL, KSHELL_CRASHED } before;

    /* Each step may itself crash, and then comes here again. Only one thread is left. */
    if (before == IN_KSHELL) {
        before = KSHELL_CRASHED;
        print("\nkshell crashed too\n");
        print_report();
    } else if (before == NOTHING_YET) {
        before = PRINTING;
        print_report();
        before = IN_KSHELL;
        run_kshell_on_new_stack();
    }
    for (;;)
        ;
}
