/* The kernel's tests from the PC: not on the Nano yet (3.7.3.2). */
#include "platform.h"

bool platform_start_is_empty(void)
{
    return false;
}

const char *platform_build(void)
{
    return "";
}

void *test_memory_alloc(size_t size)
{
    return mem_alloc(size);
}

void test_memory_free(void *memory)
{
    mem_free(memory);
}

TestEntry *test_load(void *memory, size_t size, const char **reason)
{
    (void)size;
    mem_free(memory);
    *reason = "not on the Nano yet";
    return NULL;
}
