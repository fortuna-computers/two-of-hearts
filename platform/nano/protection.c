/* Which parts of the PSRAM can be written, and which run. IDF closes its free part to code with
 * CONFIG_SPIRAM_PRE_CONFIGURE_MEMORY_PROTECTION, in entries that stay locked until a reset, so
 * that option is off, and this does the same for the kernel's own part only: see IDF's
 * cpu_region_protect.c, whose entries these are. */
#include "esp_ipc.h"
#include "hal/cache_ll.h"
#include "kernel.h"
#include "nano.h"
#include "riscv/csr.h"
#include "soc/soc.h"

/* The kernel's code, copied to the PSRAM, and its constants, which begin in another page. */
extern const char _instruction_reserved_end[], _rodata_reserved_end[];

/* The same rule for the addresses through the cache and for those around it. A macro, since the
 * number of an entry is part of an instruction. */
#define SET_ENTRY(entry, uncached_entry, address, rule)                                      \
    do {                                                                                     \
        PMP_RESET_AND_ENTRY_SET(entry, address, PMP_L | (rule));                             \
        PMP_RESET_AND_ENTRY_SET(uncached_entry, CACHE_LL_L2MEM_NON_CACHE_ADDR(address),      \
                                PMP_L | (rule));                                             \
    } while (0)

/* Each core has its own entries. PMP_TOR: from the address of the entry before to this one's. */
static void protect_kernel(void *arg)
{
    const uintptr_t page = CONFIG_MMU_PAGE_SIZE;
    uintptr_t code_end = (uintptr_t)_instruction_reserved_end;

    (void)arg;
    SET_ENTRY(10, 16, SOC_EXTRAM_LOW, 0);
    SET_ENTRY(11, 17, code_end, PMP_TOR | PMP_R | PMP_X);
    SET_ENTRY(12, 18, (code_end + page - 1) / page * page, PMP_TOR | PMP_R | PMP_W);
    SET_ENTRY(13, 19, (uintptr_t)_rodata_reserved_end, PMP_TOR | PMP_R);
}

void protection_init(void)
{
    protect_kernel(NULL);
    esp_err_t error = esp_ipc_call_blocking(!esp_cpu_get_core_id(), protect_kernel, NULL);
    if (error != ESP_OK)
        kernel_crash("cannot protect the kernel's code on the other core: %s",
                     esp_err_to_name(error));
}
