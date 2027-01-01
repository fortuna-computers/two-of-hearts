#include <stdio.h>
#include <string.h>

#include "bootloader_random.h"
#include "bt.h"
#include "c6.h"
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
#include "kernel.h"
#include "log.h"
#include "nano.h"
#include "sd.h"
#include "platform.h"
#include "riscv/encoding.h"
#include "riscv/rvruntime-frames.h"
#include "usb.h"
#include "wifi.h"

/* IDF has it (esp_system/fp_unwind.c), but in no header. */
uint32_t esp_fp_get_callers(uint32_t frame, void **callers, void **stacks, uint32_t depth);

void nano_init(void)
{
    start_empty_read();
    protection_init();
    /* Without this source of noise the numbers are only pseudo-random. It stays on: it uses
     * the ADC, which nothing else needs. */
    bootloader_random_enable();
    log_init();
    console_init();
    drivers_init();
    i2c_bus_init();
    rtc_driver_init();
    nvram_init();
    sound_driver_init();
    graphics_init();
    network_init();
    usb_init();
    sd_init();
    c6_init();
    bt_init();
    bt_keyboard_init();
    wifi_init();
    button_init();
    /* The PC tool compares the program's hash with what was built, to know whether to flash. */
    log_info("platform", "Nano, %u MB, memory protection %s, program %s",
             (unsigned)(esp_psram_get_size() / (1024 * 1024)), PROTECT_PROGRAMS ? "on" : "off",
             esp_app_get_elf_sha256_str());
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

_Noreturn void platform_restart(bool empty)
{
    start_empty_next(empty);
    /* After a crash, without what other parts of IDF want to do first, since that may wait for a
     * lock. This is how IDF itself restarts after a crash, with a watchdog in case it hangs. */
    if (threads_frozen())
        esp_restart_noos();
    esp_restart();
}

void (*message_shown_for_test)(void);

/* As kshell_be_alone. The video goes on by itself, without threads or interrupts. */
_Noreturn void platform_power_off(void)
{
    threads_freeze();
    kshell_show_off();
    if (message_shown_for_test)
        message_shown_for_test();
    for (;;)
        ;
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

/* Says which thread it was and the functions that led here, as addresses: scripts/pc-link.py
 * turns them into names, with the program that has this hash. */
static void print_functions(const RvExcFrame *fault)
{
    void *callers[32];
    uint32_t frame = (uint32_t)__builtin_frame_address(0);

    print("thread ");
    print(thread_own_name());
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

/* What the crashed kernel is doing. Each step may itself crash, and then platform_halt comes again. */
static enum { NOTHING_YET, PRINTING, SHOWING, IN_KSHELL, KSHELL_CRASHED } step;

/* Silent until somebody at the PC presses a key: perhaps nobody is there. */
static _Noreturn void run_kshell(void)
{
    char key;

    step = IN_KSHELL;
    while (console_read(&key, 1) == 1) /* what came before the crash */
        ;
    print("press a key for kshell\n");
    while (console_read(&key, 1) == 0)
        ;
    kshell_crashed();
    for (;;)
        ;
}

static _Noreturn void show_and_run_kshell(void)
{
    step = SHOWING;
    kshell_show_crash();
    if (message_shown_for_test)
        message_shown_for_test();
    run_kshell();
}

/* Little may be left of the crashed thread's stack, or nothing. With mret, since after a fault the
 * processor is still in its handler, and there the next fault would stop it for good, without a word
 * (a "lockup"). */
static _Noreturn void run_on_new_stack(void (*run)(void))
{
    static _Alignas(16) char stack[16 * 1024];

    esp_hw_stack_guard_monitor_stop(); /* it knows only the thread's stack */
    /* The zeros end the list of functions, if the next step crashes too. In mstatus: afterwards in
     * machine mode, and interrupts still off. */
    __asm__ volatile("csrw mepc, %1\n"
                     "csrc mstatus, %2\n"
                     "csrs mstatus, %3\n"
                     "mv sp, %0\n"
                     "li s0, 0\n"
                     "li ra, 0\n"
                     "mret"
                     : : "r"(stack + sizeof stack), "r"(run), "r"(MSTATUS_MPIE), "r"(MSTATUS_MPP));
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
    /* Only one thread is left. */
    if (step == IN_KSHELL) {
        step = KSHELL_CRASHED;
        print("\nkshell crashed too\n");
        print_report();
    } else if (step == SHOWING) {
        step = PRINTING;
        print("\nthe screen crashed too\n");
        print_report();
        run_on_new_stack(run_kshell);
    } else if (step == NOTHING_YET) {
        step = PRINTING;
        print_report();
        run_on_new_stack(show_and_run_kshell);
    }
    for (;;)
        ;
}
