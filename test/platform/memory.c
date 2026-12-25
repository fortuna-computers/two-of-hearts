#include "kernel.h"
#include "test.h"

#define MB (1024 * 1024)
#define MOST 33 /* one more than the memory has */

static void test_alignment(void)
{
    for (size_t size = 1; size <= 100; size++) {
        char *p = mem_alloc(size);
        CHECK(p != NULL);
        CHECK((uintptr_t)p % 16 == 0);
        if (p)
            memset(p, 0xa5, size);
        mem_free(p);
    }
}

static int fill_and_free(void)
{
    void *blocks[MOST];
    int n = 0;

    while (n < MOST && (blocks[n] = mem_alloc(MB)) != NULL)
        n++;
    for (int i = 0; i < n; i++)
        mem_free(blocks[i]);
    return n;
}

static void test_runs_out(void)
{
    int megabytes = fill_and_free();

    CHECK(megabytes > 0);
    CHECK(megabytes < MOST);
    CHECK(fill_and_free() == megabytes);
    CHECK(mem_alloc(SIZE_MAX) == NULL);
}

void kernel_main(void)
{
    test_alignment();
    test_runs_out();
    mem_free(NULL);
    test_end();
}
