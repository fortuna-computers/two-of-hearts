/* What the kernel can't write, and what programs may touch: the processor's list of areas (PMP). A
 * locked entry is also for the kernel, until a reset. The others are only for user mode, where the
 * programs run, and which is refused all that no entry has. The first entry with an address counts.
 *
 *   0 to 3   locked by the bootloader on core 0: the interrupt controller, the core's own modules
 *            (closed to programs below, by the PMS), and the ROM, which programs can read and run
 *   4        the page of traps.S that programs may run
 *   5 to 9   the running program's: 5, 6 its code (read, run), 7 its variables, which begin where the
 *            code ends, and after them its libraries, whole (read, write, run), 8, 9 the stack of its first
 *            thread (read, write). traps.S writes their addresses
 *   10 to 13, 16 to 19  the kernel's code and constants in the PSRAM, locked
 *   14       the registers of the peripherals: nothing, hiding 27
 *   15, 24 to 26, 28 to 31  the memory that the running program was given, such as a mapped block or the
 *            stack of a further thread; each is a power of two that begins at a multiple of itself (NAPOT). traps.S writes them whole
 *   20 to 23 the kernel's code in the internal memory, locked
 *   27       locked by the bootloader on core 0: the registers of the peripherals
 *
 * An entry whose rule is TOR goes from the address of the one before to its own; that one's own rule
 * may be nothing. In this chip 16, 20, 24 and 28 can't be a locked TOR (IDF's DIG-752).
 *
 * Without memory protection the list is IDF's own, but for 10 to 13 and 16 to 19. IDF closes the
 * free PSRAM to code there with CONFIG_SPIRAM_PRE_CONFIGURE_MEMORY_PROTECTION, so that option is
 * off, and this does the same for the kernel's own part only: see IDF's cpu_region_protect.c. */
#include "esp_attr.h"
#include "esp_cpu.h"
#include "esp_ipc.h"
#include "gate.h"
#include "hal/cache_ll.h"
#include "kernel.h"
#include "nano.h"
#include "riscv/csr.h"
#include "soc/hp_peri_pms_reg.h"
#include "soc/soc.h"

/* The kernel's code, copied to the PSRAM, and its constants, which begin in another page. */
extern const char _instruction_reserved_end[], _rodata_reserved_end[];
/* The end of the kernel's code in the internal memory, which starts with it. */
extern const char _iram_text_end[];

/* The same rule for the addresses through the cache and for those around it. A macro, since the
 * number of an entry is part of an instruction. */
#define SET_ENTRY(entry, uncached_entry, address, rule)                                      \
    do {                                                                                     \
        PMP_RESET_AND_ENTRY_SET(entry, address, PMP_L | (rule));                             \
        PMP_RESET_AND_ENTRY_SET(uncached_entry, CACHE_LL_L2MEM_NON_CACHE_ADDR(address),      \
                                PMP_L | (rule));                                             \
    } while (0)

/* Each core has its own entries. */
static void protect_kernel(void *arg)
{
    const uintptr_t page = CONFIG_MMU_PAGE_SIZE;
    uintptr_t code_end = (uintptr_t)_instruction_reserved_end;

    (void)arg;
    SET_ENTRY(10, 16, SOC_EXTRAM_LOW, 0);
    SET_ENTRY(11, 17, code_end, PMP_TOR | PMP_R | PMP_X);
    /* What is left of the last page of the code: without a rule programs can't touch it, but IDF's own
     * list has a locked one further on, which would refuse it to the kernel too. */
    SET_ENTRY(12, 18, (code_end + page - 1) / page * page,
              PROTECT_PROGRAMS ? 0 : PMP_TOR | PMP_R | PMP_W);
    SET_ENTRY(13, 19, (uintptr_t)_rodata_reserved_end, PMP_TOR | PMP_R);
#if PROTECT_PROGRAMS
    SET_ENTRY(20, 22, SOC_IRAM_LOW, 0);
    SET_ENTRY(21, 23, (uintptr_t)_iram_text_end, PMP_TOR | PMP_R | PMP_X);
#endif
}

#if PROTECT_PROGRAMS

/* The same as IDF's esp_cpu_configure_invalid_regions, which can't be called: the addresses where
 * there is nothing, closed to all, in another list (PMA). */
static inline __attribute__((always_inline)) void close_gaps(void)
{
    const unsigned none = PMA_L | PMA_EN;
    const unsigned all = PMA_L | PMA_EN | PMA_R | PMA_W | PMA_X;

    PMA_RESET_AND_ENTRY_SET_NAPOT(0, 0, SOC_CPU_SUBSYSTEM_LOW, PMA_NAPOT | none);
    PMA_RESET_AND_ENTRY_SET_TOR(1, SOC_CPU_SUBSYSTEM_HIGH, none);
    PMA_RESET_AND_ENTRY_SET_TOR(2, SOC_SPM_LOW, PMA_TOR | none);
    PMA_RESET_AND_ENTRY_SET_TOR(3, SOC_SPM_HIGH, none);
    PMA_RESET_AND_ENTRY_SET_TOR(4, CPU_PERIPH_LOW, PMA_TOR | none);
    PMA_RESET_AND_ENTRY_SET_TOR(5, CPU_PERIPH_HIGH, none);
    PMA_RESET_AND_ENTRY_SET_TOR(6, SOC_IROM_LOW, PMA_TOR | none);
    PMA_RESET_AND_ENTRY_SET_NAPOT(7, SOC_DROM_HIGH, SOC_EXTRAM_LOW - SOC_DROM_HIGH,
                                  PMA_NAPOT | none);
    PMA_RESET_AND_ENTRY_SET_TOR(8, SOC_EXTRAM_HIGH, none);
    PMA_RESET_AND_ENTRY_SET_TOR(9, SOC_IROM_MASK_LOW, PMA_TOR | none);
    PMA_RESET_AND_ENTRY_SET_TOR(10, SOC_IROM_MASK_HIGH, none);
    PMA_RESET_AND_ENTRY_SET_TOR(11, SOC_IRAM_LOW, PMA_TOR | none);
    PMA_RESET_AND_ENTRY_SET_NAPOT(12, SOC_DRAM_HIGH, SOC_PERIPHERAL_LOW - SOC_DRAM_HIGH,
                                  PMA_NAPOT | none);
    PMA_RESET_AND_ENTRY_SET_NAPOT(13, SOC_IROM_LOW, SOC_PERIPHERAL_LOW - SOC_IROM_LOW,
                                  PMA_NAPOT | all);
    PMA_RESET_AND_ENTRY_SET_TOR(14, CACHE_LL_L2MEM_NON_CACHE_ADDR(SOC_DRAM_HIGH), none);
    PMA_RESET_AND_ENTRY_SET_TOR(15, UINT32_MAX, PMA_TOR | none);
}

/* In place of IDF's, which each core calls as it starts, and whose entries are locked. The linker
 * puts it there (kernel.cmake). */
void __wrap_esp_cpu_configure_region_protection(void);

void IRAM_ATTR __wrap_esp_cpu_configure_region_protection(void)
{
    close_gaps();
#define CLEAR(entry) PMP_ENTRY_CFG_RESET(entry)
    CLEAR(4); CLEAR(5); CLEAR(6); CLEAR(7); CLEAR(8); CLEAR(9); CLEAR(10); CLEAR(11);
    CLEAR(12); CLEAR(13); CLEAR(14); CLEAR(15); CLEAR(16); CLEAR(17); CLEAR(18); CLEAR(19);
    CLEAR(20); CLEAR(21); CLEAR(22); CLEAR(23); CLEAR(24); CLEAR(25); CLEAR(26); CLEAR(28);
    CLEAR(29); CLEAR(30); CLEAR(31);
#undef CLEAR
    PMP_ENTRY_SET((PROGRAM_ENTRY + 1), 0, PMP_TOR | PMP_R | PMP_X);
    PMP_ENTRY_SET((PROGRAM_ENTRY + 2), 0, PMP_TOR | PMP_R | PMP_W | PMP_X);
    PMP_ENTRY_SET((PROGRAM_ENTRY + 4), 0, PMP_TOR | PMP_R | PMP_W);
    PMP_ENTRY_SET(14, PMPADDR_NAPOT(SOC_PERIPHERAL_LOW, SOC_PERIPHERAL_HIGH), PMP_NAPOT);
}

/* traps.S */
extern const char program_page[];
extern const uint32_t trap_table[48];
void trap_exception(void);

/* IDF's (riscv/vectors_clic.S). */
extern const uint32_t _mtvt_table[48];
void _panic_handler(void);
void _interrupt_handler(void);

/* Another version of IDF could have other handlers in other places. Without this, the wrong one
 * would run, some day. */
static void check_table(void)
{
    /* What takes the place of each of IDF's handlers: the first of its kind. */
    enum { A_PANIC = 0, AN_INTERRUPT = 16, FROM_OTHER_CORE = 44 };

    for (int i = 0; i < 48; i++) {
        int same = _mtvt_table[i] == (uint32_t)_panic_handler       ? A_PANIC
                   : _mtvt_table[i] == (uint32_t)_interrupt_handler ? AN_INTERRUPT
                                                                    : FROM_OTHER_CORE;
        if (trap_table[i] != trap_table[same] || (same == FROM_OTHER_CORE && i != FROM_OTHER_CORE))
            kernel_crash("traps.S doesn't have IDF's handler of interrupt %d", i);
    }
}

/* Programs run only on this core. */
static void allow_user_mode(void)
{
    /* Closes to user mode the core's own modules, which entry 1 leaves open. */
    REG_CLR_BIT(PMS_CORE0_UM_HP_PERI_PMS_REG0_REG,
                PMS_CORE0_UM_TRACE0_ALLOW | PMS_CORE0_UM_TRACE1_ALLOW |
                    PMS_CORE0_UM_CPU_BUS_MON_ALLOW | PMS_CORE0_UM_L2MEM_MON_ALLOW |
                    PMS_CORE0_UM_SPM_MON_ALLOW | PMS_CORE0_UM_CACHE_ALLOW);

    /* The page of PROGRAM_PAGE_SIZE bytes, as a NAPOT area. */
    PMP_ENTRY_SET(4, (uintptr_t)program_page | (PROGRAM_PAGE_SIZE - 1) >> 1,
                  PMP_NAPOT | PMP_R | PMP_X);

    check_table();
    UBaseType_t before = portSET_INTERRUPT_MASK_FROM_ISR();
    RV_WRITE_CSR(mscratch, 0);
    esp_cpu_intr_set_ivt_addr((const void *)trap_exception);
    esp_cpu_intr_set_mtvt_addr(trap_table);
    portCLEAR_INTERRUPT_MASK_FROM_ISR(before);
}

#endif

void protection_init(void)
{
    protect_kernel(NULL);
    esp_err_t error = esp_ipc_call_blocking(!esp_cpu_get_core_id(), protect_kernel, NULL);
    if (error != ESP_OK)
        kernel_crash("cannot protect the kernel's code on the other core: %s",
                     esp_err_to_name(error));
#if PROTECT_PROGRAMS
    if (esp_cpu_get_core_id() != 0)
        kernel_crash("protection_init called on core 1");
    allow_user_mode();
#endif
}
