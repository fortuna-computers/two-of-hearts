/* What platform.h tells about the inside of the kernel. What changes after a crash is in the
 * crash tests of each platform. */
#include "kernel.h"
#include "test.h"

#define KB 1024
#define MB (1024 * KB)
#define MOST 64

/* Fills info with the thread of this name. False if there is none. */
static bool find(const char *name, ThreadInfo *info)
{
    static ThreadInfo list[MOST];
    size_t count = threads_list(list, MOST);
    bool found = false;

    CHECK(count > 0);
    CHECK(count <= MOST);
    for (size_t i = 0; i < count && i < MOST; i++) {
        if (strcmp(list[i].name, name) != 0)
            continue;
        CHECK(!found);
        found = true;
        *info = list[i];
    }
    return found;
}

static Thread *start(const char *name, void (*run)(void *), void *arg, size_t stack, int priority)
{
    Thread *t = thread_create(name, run, arg, stack, priority);

    CHECK(t != NULL);
    if (!t)
        test_end();
    return t;
}

static void wait_until_gone(const char *name)
{
    uint64_t start_us = time_now_us();
    ThreadInfo info;

    while (find(name, &info) && time_now_us() - start_us < SOON_US)
        thread_sleep(5);
    CHECK(!find(name, &info));
}

static void test_memory(void)
{
    MemInfo before, during, after;

    mem_info(&before);
    size_t size_before = mem_free_size();
    void *block = mem_alloc(MB);
    mem_info(&during);
    size_t size_during = mem_free_size();
    mem_free(block);
    mem_info(&after);
    size_t size_after = mem_free_size();

    CHECK(size_before == before.free && size_during == during.free && size_after == after.free);
    CHECK(block != NULL);
    CHECK(before.total > 24 * MB);
    CHECK(before.total <= 32 * MB);
    CHECK(before.free <= before.total);
    CHECK(before.largest <= before.free);
    CHECK(before.largest >= MB);
    CHECK(before.free - during.free >= MB);
    CHECK(before.free - during.free < MB + 4 * KB);
    CHECK(during.total == before.total);
    CHECK(after.free == before.free);
}

/* ---- Threads ---- */

static atomic_bool stop;

static void wait_for_stop(void *arg)
{
    (void)arg;
    while (!atomic_load(&stop))
        thread_sleep(5);
}

static void calculate(void *arg)
{
    (void)arg;
    while (!atomic_load(&stop))
        ;
}

static void test_come_and_go(void)
{
    ThreadInfo info, one;

    atomic_store(&stop, false);
    CHECK(!find("coming", &info));
    size_t before = threads_list(NULL, 0);
    Thread *t = start("coming", wait_for_stop, NULL, 8 * KB, PRIORITY_HIGH);
    CHECK(find("coming", &info));
    CHECK(info.thread == t);
    CHECK(info.priority == PRIORITY_HIGH);
    CHECK(threads_list(NULL, 0) == before + 1);
    CHECK(threads_list(&one, 1) == before + 1);
    CHECK(one.name[0] != '\0');
    CHECK(thread_info(t, &one) && one.thread == t && strcmp(one.name, "coming") == 0);
    CHECK(one.priority == PRIORITY_HIGH);
    WAIT_SOON(thread_info(t, &one) && one.stack_used > 0); /* on the PC, once it has begun */
    CHECK(one.stack >= 8 * KB && one.stack_used > 0 && one.stack_used < one.stack);
    atomic_store(&stop, true);
    wait_until_gone("coming");
    one.priority = 77;
    CHECK(!thread_info(t, &one) && one.priority == 77);
    CHECK(threads_list(NULL, 0) == before);
}

static void test_processor_time(void)
{
    ThreadInfo busy = { 0 }, idle = { 0 }, info;
    uint64_t start_us = time_now_us();

    atomic_store(&stop, false);
    start("idle", wait_for_stop, NULL, 8 * KB, PRIORITY_NORMAL);
    start("busy", calculate, NULL, 8 * KB, PRIORITY_NORMAL);
    /* Not a fixed time: on a busy PC a thread may get little of the processor. */
    do {
        thread_sleep(10);
        CHECK(find("busy", &busy));
        CHECK(thread_info(busy.thread, &info) && info.cpu_us >= busy.cpu_us);
        CHECK(busy.cpu_us != CPU_TIME_UNKNOWN);
    } while (busy.cpu_us < 100000 && time_now_us() - start_us < SOON_US);
    CHECK(busy.cpu_us >= 100000);
    CHECK(busy.cpu_us <= time_now_us() - start_us);
    CHECK(find("idle", &idle));
    CHECK(idle.cpu_us < 50000);

    CHECK(find("busy", &info));
    CHECK(info.cpu_us >= busy.cpu_us);
    atomic_store(&stop, true);
    wait_until_gone("busy");
    wait_until_gone("idle");
}

static void use_stack(size_t size)
{
    volatile char used[8 * KB];

    for (size_t i = 0; i < size; i++)
        used[i] = (char)i;
    (void)used[0];
}

static void use_8_kb(void *arg)
{
    use_stack(8 * KB);
    wait_for_stop(arg);
}

static void test_stack(void)
{
    ThreadInfo deep = { 0 }, flat = { 0 };
    uint64_t start_us = time_now_us();

    atomic_store(&stop, false);
    start("flat", wait_for_stop, NULL, 32 * KB, PRIORITY_NORMAL);
    start("deep", use_8_kb, NULL, 32 * KB, PRIORITY_NORMAL);
    do {
        thread_sleep(10);
        CHECK(find("flat", &flat));
        CHECK(find("deep", &deep));
    } while ((flat.stack_used == 0 || deep.stack_used < 8 * KB) &&
             time_now_us() - start_us < SOON_US);
    CHECK(flat.stack >= 32 * KB);
    CHECK(deep.stack == flat.stack);
    CHECK(flat.stack_used > 0);
    CHECK(flat.stack_used < 24 * KB);
    CHECK(deep.stack_used >= 8 * KB);
    CHECK(deep.stack_used <= 8 * KB + flat.stack_used + KB);
    atomic_store(&stop, true);
    wait_until_gone("deep");
    wait_until_gone("flat");
}

/* ---- Addresses ---- */

static int variable = 1;

static void test_accessible(void)
{
    int local = 0;
    char *block = mem_alloc(100 * KB);
    const char *last = (const char *)UINTPTR_MAX;
    /* The kernel's own: on the Nano those of a test are in memory like any other. */
    const char *constant = error_text(ERROR_NO_MEMORY);
    const void *code = (const void *)mem_alloc;

    CHECK(mem_accessible(&variable, sizeof variable, false));
    CHECK(mem_accessible(&variable, sizeof variable, true));
    CHECK(mem_accessible(&local, sizeof local, true));
    CHECK(mem_accessible(block, 100 * KB, false));
    CHECK(mem_accessible(block, 100 * KB, true));
    CHECK(mem_accessible(constant, 4, false));
    CHECK(!mem_accessible(constant, 4, true));
    CHECK(mem_accessible(code, 4, false));
    CHECK(!mem_accessible(code, 4, true));

    CHECK(!mem_accessible(NULL, 1, false));
    CHECK(!mem_accessible((const void *)8, 4, true));
    CHECK(!mem_accessible(last - 4095, 4, false));
    CHECK(!mem_accessible(last - 4095, 4096, true));
    CHECK(!mem_accessible(last, 2, false));

    /* These start well and end badly. */
    CHECK(!mem_accessible(&variable, SIZE_MAX / 2, false));
    CHECK(!mem_accessible(&variable, SIZE_MAX / 2, true));
    CHECK(!mem_accessible(&variable, SIZE_MAX, false));

    CHECK(mem_accessible(NULL, 0, false));
    CHECK(mem_accessible(last, 0, true));
    mem_free(block);
}

void kernel_main(void)
{
    test_memory();
    test_come_and_go();
    test_processor_time();
    test_stack();
    test_accessible();
    test_end();
}
