#include "esp_heap_caps.h"
#include "nano.h"
#include "platform.h"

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

void mem_free(void *p)
{
    heap_caps_free(p);
}
