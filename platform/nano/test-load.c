/* The kernel's tests from the PC, which are not in the kernel. The PC links each one for the address that
 * test_memory_alloc gave, so here nothing is left to correct. */
#include <stdio.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "nano.h"
#include "platform.h"

/* ---- The empty start ---- */

#define EMPTY 0x454d5054u

/* It keeps its value in a restart by software, also after a crash. After power came it can have any. */
static RTC_NOINIT_ATTR uint32_t next_start;
static bool start_is_empty;

void start_empty_next(bool empty)
{
    next_start = empty ? EMPTY : 0;
}

void start_empty_read(void)
{
    start_is_empty = next_start == EMPTY && esp_reset_reason() != ESP_RST_POWERON;
    next_start = 0;
}

bool platform_start_is_empty(void)
{
    return start_is_empty;
}

/* ---- A test ---- */

/* The hash of the program's file. The same text each time, so it doesn't matter if two threads write it. */
const char *platform_build(void)
{
    static char build[2 * 32 + 1];
    const uint8_t *hash = esp_app_get_description()->app_elf_sha256;

    for (int i = 0; i < 32; i++)
        snprintf(build + 2 * i, 3, "%02x", hash[i]);
    return build;
}

static size_t round_up(size_t size)
{
    return (size + AREA_ALIGNMENT - 1) / AREA_ALIGNMENT * AREA_ALIGNMENT;
}

/* With zeros, since the PC doesn't send the variables that start as zero. */
void *test_memory_alloc(size_t size)
{
    if (size > SIZE_MAX - AREA_ALIGNMENT)
        return NULL;
    void *memory = heap_caps_aligned_alloc(AREA_ALIGNMENT, round_up(size), MALLOC_CAP_SPIRAM);
    if (memory)
        memset(memory, 0, round_up(size));
    return memory;
}

void test_memory_free(void *memory)
{
    heap_caps_free(memory);
}

/* It starts with the entry (test/nano/test.ld). */
TestEntry *test_load(void *memory, size_t size, const char **reason)
{
    (void)reason;
    code_make_runnable(memory, round_up(size));
    return (TestEntry *)memory;
}
