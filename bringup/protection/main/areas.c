// Entry by entry:
//   0 to 3, 27   locked by the bootloader; only a reset changes them
//   4            for areas_lock_kernel_code
//   5, 6         start of the program's code; its end (read, run)
//   7            end of its variables, which begin where the code ends (read, write)
//   8, 9         start of its stack; its end (read, write)
//   10           the registers of the peripherals: nothing, hiding 27
// User mode is refused what is in no entry, and the kernel, in machine mode, is stopped only by
// locked ones. So nothing else is needed, and a "refuse everything" at the end would only disable the
// entries after it.
#include <stddef.h>

#include "areas.h"
#include "esp_attr.h"
#include "esp_cpu.h"
#include "hal/cache_ll.h"
#include "riscv/csr.h"
#include "soc/soc.h"

// Not cleared at start, since it is written before the variables are.
__NOINIT_ATTR entry_t areas_before[2][PMP_ENTRIES];

// An entry's number is part of the instruction.
#define FOR_ALL_ENTRIES(DO)                                                                        \
    DO(0) DO(1) DO(2) DO(3) DO(4) DO(5) DO(6) DO(7) DO(8) DO(9) DO(10) DO(11) DO(12) DO(13) DO(14) \
    DO(15) DO(16) DO(17) DO(18) DO(19) DO(20) DO(21) DO(22) DO(23) DO(24) DO(25) DO(26) DO(27)     \
    DO(28) DO(29) DO(30) DO(31)

IRAM_ATTR void areas_read(entry_t entries[PMP_ENTRIES])
{
#define READ(n) entries[n] = (entry_t){PMP_ENTRY_CFG_READ(n), PMP_ENTRY_ADDR_READ(n)};
    FOR_ALL_ENTRIES(READ)
#undef READ
}

// The same as IDF's esp_cpu_configure_invalid_regions, which can't be called: addresses where there
// is nothing, for all modes, in another list (PMA).
static inline __attribute__((always_inline)) void refuse_gaps(void)
{
    const unsigned NONE = PMA_L | PMA_EN;
    const unsigned RWX = PMA_L | PMA_EN | PMA_R | PMA_W | PMA_X;

    PMA_RESET_AND_ENTRY_SET_NAPOT(0, 0, SOC_CPU_SUBSYSTEM_LOW, PMA_NAPOT | NONE);
    PMA_RESET_AND_ENTRY_SET_TOR(1, SOC_CPU_SUBSYSTEM_HIGH, NONE);
    PMA_RESET_AND_ENTRY_SET_TOR(2, SOC_SPM_LOW, PMA_TOR | NONE);
    PMA_RESET_AND_ENTRY_SET_TOR(3, SOC_SPM_HIGH, NONE);
    PMA_RESET_AND_ENTRY_SET_TOR(4, CPU_PERIPH_LOW, PMA_TOR | NONE);
    PMA_RESET_AND_ENTRY_SET_TOR(5, CPU_PERIPH_HIGH, NONE);
    PMA_RESET_AND_ENTRY_SET_TOR(6, SOC_IROM_LOW, PMA_TOR | NONE);
    PMA_RESET_AND_ENTRY_SET_NAPOT(7, SOC_DROM_HIGH, SOC_EXTRAM_LOW - SOC_DROM_HIGH, PMA_NAPOT | NONE);
    PMA_RESET_AND_ENTRY_SET_TOR(8, SOC_EXTRAM_HIGH, NONE);
    PMA_RESET_AND_ENTRY_SET_TOR(9, SOC_IROM_MASK_LOW, PMA_TOR | NONE);
    PMA_RESET_AND_ENTRY_SET_TOR(10, SOC_IROM_MASK_HIGH, NONE);
    PMA_RESET_AND_ENTRY_SET_TOR(11, SOC_IRAM_LOW, PMA_TOR | NONE);
    PMA_RESET_AND_ENTRY_SET_NAPOT(12, SOC_DRAM_HIGH, SOC_PERIPHERAL_LOW - SOC_DRAM_HIGH,
                                  PMA_NAPOT | NONE);
    PMA_RESET_AND_ENTRY_SET_NAPOT(13, SOC_IROM_LOW, SOC_PERIPHERAL_LOW - SOC_IROM_LOW,
                                  PMA_NAPOT | RWX);
    PMA_RESET_AND_ENTRY_SET_TOR(14, CACHE_LL_L2MEM_NON_CACHE_ADDR(SOC_DRAM_HIGH), NONE);
    PMA_RESET_AND_ENTRY_SET_TOR(15, UINT32_MAX, PMA_TOR | NONE);
}

// The linker puts it in the place of IDF's, which each core calls as it starts.
void __wrap_esp_cpu_configure_region_protection(void);

IRAM_ATTR void __wrap_esp_cpu_configure_region_protection(void)
{
    areas_read(areas_before[esp_cpu_get_core_id()]);
    refuse_gaps();
#define CLEAR(n) PMP_ENTRY_CFG_RESET(n);
    FOR_ALL_ENTRIES(CLEAR)
#undef CLEAR
    PMP_ENTRY_SET(6, 0, PMP_TOR | PMP_R | PMP_X);
    PMP_ENTRY_SET(7, 0, PMP_TOR | PMP_R | PMP_W);
    PMP_ENTRY_SET(9, 0, PMP_TOR | PMP_R | PMP_W);
    PMP_ENTRY_SET(10, PMPADDR_NAPOT(SOC_PERIPHERAL_LOW, SOC_PERIPHERAL_HIGH), PMP_NAPOT);
}

areas_t areas_make(const void *code, const void *variables, const void *variables_end,
                   const void *stack, const void *stack_end)
{
    return (areas_t){(uintptr_t)code >> PMP_SHIFT, (uintptr_t)variables >> PMP_SHIFT,
                     (uintptr_t)variables_end >> PMP_SHIFT, (uintptr_t)stack >> PMP_SHIFT,
                     (uintptr_t)stack_end >> PMP_SHIFT};
}

IRAM_ATTR void areas_load(const areas_t *areas)
{
    static const areas_t none = {0};

    if (areas == NULL)
        areas = &none;
    RV_WRITE_CSR(CSR_PMPADDR0 + 5, areas->code);
    RV_WRITE_CSR(CSR_PMPADDR0 + 6, areas->variables);
    RV_WRITE_CSR(CSR_PMPADDR0 + 7, areas->variables_end);
    RV_WRITE_CSR(CSR_PMPADDR0 + 8, areas->stack);
    RV_WRITE_CSR(CSR_PMPADDR0 + 9, areas->stack_end);
}

void areas_lock_kernel_code(void)
{
    // One entry that begins at the PSRAM and covers the first 64 KB of the code, enough to see what
    // the lock does.
    PMP_RESET_AND_ENTRY_SET(4, PMPADDR_NAPOT(SOC_EXTRAM_LOW, SOC_EXTRAM_LOW + 0x10000),
                            PMP_NAPOT | PMP_L | PMP_R | PMP_X);
}
