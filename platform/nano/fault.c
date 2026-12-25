/* Whatever goes wrong under the kernel (faults, stacks that ran out, IDF's own aborts, blocked
 * interrupts) ends as a kernel crash. The linker puts __wrap_esp_panic_handler in the place of
 * IDF's handler (kernel.cmake). */
#include <string.h>

#include "esp_private/panic_internal.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/wdt_hal.h"
#include "kernel.h"
#include "nano.h"
#include "riscv/rvruntime-frames.h"
#include "soc/soc.h"

/* The RISC-V numbers of the faults that have a text of their own. */
enum { INVALID_INSTRUCTION = 2, READ_FAULT = 5, WRITE_FAULT = 7 };

const void *fault_registers;

/* IDF has just set it to restart the board in 10 s. */
static void stop_rtc_watchdog(void)
{
    wdt_hal_context_t watchdog = RWDT_HAL_CONTEXT_DEFAULT();

    wdt_hal_write_protect_disable(&watchdog);
    wdt_hal_disable(&watchdog);
    wdt_hal_write_protect_enable(&watchdog);
}

/* kernel_crash and the C library have thread-local variables. Before the first thread, nothing
 * has given them a place. */
static void give_thread_locals(void)
{
    extern const char _thread_local_data_start[], _thread_local_data_end[];
    static _Alignas(16) char place[1024];

    memcpy(place, _thread_local_data_start,
           (size_t)(_thread_local_data_end - _thread_local_data_start));
    __asm__ volatile("mv tp, %0" : : "r"(place));
}

/* IDF calls it with the other core stopped, and never expects it to return. */
_Noreturn void __wrap_esp_panic_handler(panic_info_t *info);

_Noreturn void __wrap_esp_panic_handler(panic_info_t *info)
{
    const RvExcFrame *registers = info->frame;

    stop_rtc_watchdog();
    if (xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED)
        give_thread_locals();
    fault_registers = registers;

    if (g_panic_abort)
        kernel_crash("%s", g_panic_abort_details ? g_panic_abort_details : "abort");
    if (info->pseudo_excause) {
        if (registers->mcause == ETS_ASSIST_DEBUG_INUM)
            kernel_crash("stack overflow in thread %s", running_thread_name());
        kernel_crash("%s", info->reason);
    }
    switch (registers->mcause) {
    case INVALID_INSTRUCTION:
        kernel_crash("invalid instruction at 0x%lx", (unsigned long)registers->mepc);
    case READ_FAULT:
    case WRITE_FAULT:
        kernel_crash("memory fault at 0x%lx", (unsigned long)registers->mtval);
    default:
        kernel_crash("%s at 0x%lx", info->reason, (unsigned long)registers->mepc);
    }
}
