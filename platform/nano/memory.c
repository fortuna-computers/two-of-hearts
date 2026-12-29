#include "esp_cpu.h"
#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#include "freertos/FreeRTOS.h"
#include "hal/mmu_hal.h"
#include "hal/mmu_ll.h"
#include "nano.h"
#include "platform.h"

/* The heap's own headers, which expect this, for heap_locked_by_stopped_core. */
#define MULTI_HEAP_FREERTOS
#include "multi_heap_platform.h"
#include "heap_private.h"

#define MEMORY_SIZE (32u * 1024 * 1024)

static void *alloc(size_t size)
{
    return heap_caps_aligned_alloc(16, size, MALLOC_CAP_SPIRAM);
}

void *mem_alloc(size_t size)
{
    if (size > MEMORY_SIZE)
        return NULL;
    if (size == 0) /* IDF would give NULL */
        size = 1;

    void *p = alloc(size);
    if (!p) {
        threads_free_ended();
        p = alloc(size);
    }
    return p;
}

void *mem_alloc_area(size_t *size)
{
    if (!PROTECT_PROGRAMS)
        return mem_alloc(*size);
    if (*size > MEMORY_SIZE)
        return NULL;

    size_t area = area_size(*size);
    void *p = heap_caps_aligned_alloc(area, area, MALLOC_CAP_SPIRAM);
    if (!p) {
        threads_free_ended();
        p = heap_caps_aligned_alloc(area, area, MALLOC_CAP_SPIRAM);
    }
    if (p)
        *size = area;
    return p;
}

void mem_free(void *p)
{
    heap_caps_free(p);
}

/* ---- Looking inside ---- */

/* FreeRTOS has it (port.c), but in no header: how many spinlocks each core holds. */
extern volatile UBaseType_t port_uxCriticalNesting[];

/* Was the other core stopped while it held the lock of one of these heaps? This one can take it
 * again even if it crashed inside the heap. */
static bool heap_locked_by_stopped_core(void)
{
    const uint32_t mine = esp_cpu_get_core_id() == 0 ? SPINLOCK_OWNER_ID_0 : SPINLOCK_OWNER_ID_1;
    const heap_t *heap;

    SLIST_FOREACH(heap, &registered_heaps, next)
        if (heap_caps_match(heap, MALLOC_CAP_SPIRAM) && heap->heap_mux.owner != SPINLOCK_FREE &&
            heap->heap_mux.owner != mine)
            return true;
    return false;
}

size_t mem_free_size(void)
{
    /* Only adds up counters, without a lock: no need to care for a stopped core. */
    return heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
}

void mem_info(MemInfo *info)
{
    multi_heap_info_t heap;

    *info = (MemInfo){ 0 };
    if (threads_frozen() && heap_locked_by_stopped_core())
        return;
    heap_caps_get_info(&heap, MALLOC_CAP_SPIRAM);
    info->total = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
    info->free = heap.total_free_bytes;
    info->largest = heap.largest_free_block;
}

/* The program, copied to the PSRAM: first the code, then, in another page, the constants. The
 * code that is in the internal memory is at its start. */
extern const char _instruction_reserved_end[], _rodata_reserved_end[], _iram_text_end[];

static uintptr_t page_end(const char *p)
{
    return ((uintptr_t)p + CONFIG_MMU_PAGE_SIZE - 1) / CONFIG_MMU_PAGE_SIZE * CONFIG_MMU_PAGE_SIZE;
}

/* A page of flash that some code has asked IDF to show in the memory. */
static bool is_mapped_flash(uintptr_t p)
{
    if (p < SOC_DROM_LOW || p >= SOC_DROM_HIGH)
        return false;

    /* The answer comes in two steps, which no other thread may mix with its own. */
    UBaseType_t before = portSET_INTERRUPT_MASK_FROM_ISR();
    bool mapped = mmu_ll_check_entry_valid(MMU_LL_FLASH_MMU_ID,
                                           mmu_ll_get_entry_id(MMU_LL_FLASH_MMU_ID, p));
    portCLEAR_INTERRUPT_MASK_FROM_ISR(before);
    return mapped;
}

/* Known from the map of the memory, not by trying: reading a register can change it. */
static bool can_read(uintptr_t p)
{
    /* The start of the internal memory is the cache's. */
    if (p >= SOC_DRAM_LOW + CONFIG_CACHE_L2_CACHE_SIZE && p < SOC_DRAM_HIGH)
        return true;
    if (p >= SOC_EXTRAM_LOW && p < page_end(_rodata_reserved_end))
        return true;
    return esp_ptr_external_ram((const void *)p) || is_mapped_flash(p);
}

static bool overlaps(uintptr_t start, uintptr_t last, uintptr_t from, uintptr_t end)
{
    return start < end && last >= from;
}

bool mem_accessible(const void *p, size_t size, bool write)
{
    const uintptr_t step = 4096; /* no hole is smaller */
    uintptr_t start = (uintptr_t)p, last = start + size - 1;

    if (size == 0)
        return true;
    if (last < start) /* it goes past the last address */
        return false;
    for (uintptr_t at = start;; at = at / step * step + step) {
        if (!can_read(at))
            return false;
        if (at / step == last / step)
            break;
    }
    if (!can_read(last))
        return false;
    return !write ||
           !(overlaps(start, last, SOC_DROM_LOW, SOC_DROM_HIGH) ||
             overlaps(start, last, SOC_DRAM_LOW, (uintptr_t)_iram_text_end) ||
             overlaps(start, last, SOC_EXTRAM_LOW, (uintptr_t)_instruction_reserved_end) ||
             overlaps(start, last, page_end(_instruction_reserved_end),
                      page_end(_rodata_reserved_end)));
}
