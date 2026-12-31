/* The memory checks of make test-memory: a program that touches what isn't its own crashes, even if
 * Linux would let it. */
#include "kernel.h"
#include "pc.h"
#include "running.h"

#include "../programs/checked.h"

static int outside = 7;

typedef struct {
    int what;
    void *address;
    atomic_uintptr_t shown; /* the address of the program's variable */
    atomic_bool let_go;
    atomic_bool started;
} Orders;

static long answer(void *context, long number, const long args[6])
{
    Orders *orders = context;

    switch (number) {
    case CHECKED_ASK_WHAT:
        return orders->what;
    case CHECKED_ASK_ADDRESS:
        atomic_store(&orders->started, true);
        return (long)orders->address;
    case CHECKED_ASK_STACK:
        return (long)thread_self()->program.stack_start;
    case CHECKED_ASK_OUTSIDE:
        return (long)&outside;
    case CHECKED_SHOW:
        atomic_store(&orders->shown, (uintptr_t)args[0]);
        while (!atomic_load(&orders->let_go))
            thread_sleep(1);
        return 0;
    }
    CHECK(false);
    return 0;
}

static CodeEnd run_checked(int what, void *address)
{
    Code *code = load("checked");
    Orders orders = { .what = what, .address = address };
    Running r;

    start_running(&r, code, answer, &orders);
    CodeEnd end = finish(&r);
    code_unload(code);
    return end;
}

static bool starts_with(const char *text, const char *start)
{
    return strncmp(text, start, strlen(start)) == 0;
}

static void check_crashed(const CodeEnd *end, const char *what, const char *where)
{
    CHECK(end->reason == CODE_CRASHED);
    CHECK(strcmp(end->what, what) == 0);
    CHECK(starts_with(end->where, where));
    if (strcmp(end->what, what) != 0 || !starts_with(end->where, where)) {
        char text[320];

        snprintf(text, sizeof text, "%s | %s\nexpected: %s | %s\n", end->what, end->where, what,
                 where);
        test_print(text);
    }
}

static void check_refused(int what, void *address, const char *access, const char *where)
{
    CodeEnd end = run_checked(what, address);
    char text[64];

    snprintf(text, sizeof text, "%s 0x%lx: not the program's memory", access,
             (unsigned long)address);
    check_crashed(&end, text, where);
}

static void test_outside(void)
{
    check_refused(WRITE_OUTSIDE, &outside, "write to", "write_outside, checked.c:38");
    CHECK(outside == 7);
    check_refused(READ_OUTSIDE, &outside, "read from", "read_outside, checked.c:43");
}

static void test_sizes(void)
{
    static _Alignas(16) char kernels[64], zeros[64];

    check_refused(WRITE_1, kernels, "write to", "write_1, checked.c:");
    check_refused(WRITE_2, kernels, "write to", "write_2, checked.c:");
    check_refused(WRITE_4, kernels, "write to", "write_4, checked.c:");
    check_refused(WRITE_8, kernels, "write to", "write_8, checked.c:");
    check_refused(WRITE_WHOLE, kernels, "write to", "write_whole, checked.c:");
    check_refused(READ_1, kernels, "read from", "read_1, checked.c:");
    check_refused(READ_2, kernels, "read from", "read_2, checked.c:");
    check_refused(READ_4, kernels, "read from", "read_4, checked.c:");
    check_refused(READ_8, kernels, "read from", "read_8, checked.c:");
    check_refused(READ_WHOLE, kernels, "read from", "read_whole, checked.c:");
    CHECK(memcmp(kernels, zeros, sizeof kernels) == 0);
}

/* The end of its variables, where Linux still has the rest of the page. */
static void test_edges(void)
{
    CodeEnd end = run_checked(WRITE_LAST_BYTE, NULL);

    CHECK(end.reason == CODE_FINISHED);
    static const struct {
        int what;
        const char *where;
    } wrong[] = {
        { WRITE_NEXT_BYTE, "write_1, checked.c:" },
        { WRITE_ACROSS, "write_whole, checked.c:" },
        { WRITE_CONSTANT, "write_1, checked.c:" },
    };
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        end = run_checked(wrong[i].what, NULL);
        CHECK(end.reason == CODE_CRASHED);
        CHECK(starts_with(end.what, "write to 0x"));
        CHECK(strstr(end.what, ": not the program's memory") != NULL);
        CHECK(starts_with(end.where, wrong[i].where));
    }
}

static void test_other_program(void)
{
    Code *code = load("checked");
    Orders orders = { .what = SHOW_VARIABLE };
    Running other;

    start_running(&other, code, answer, &orders);
    while (atomic_load(&orders.shown) == 0)
        thread_sleep(1);

    void *variable = (void *)atomic_load(&orders.shown);
    check_refused(WRITE_4, variable, "write to", "write_4, checked.c:");
    check_refused(READ_4, variable, "read from", "read_4, checked.c:");

    atomic_store(&orders.let_go, true);
    CodeEnd end = finish(&other);
    CHECK(end.reason == CODE_FINISHED);
    CHECK(end.result == 5);
    code_unload(code);
}

static void test_no_false_alarm(void)
{
    CodeEnd end = run_checked(USE_OWN_MEMORY, NULL);

    CHECK(end.reason == CODE_FINISHED);
    CHECK(end.result == 0);
    if (end.reason == CODE_CRASHED) {
        test_print(end.what);
        test_print("\n");
    }
}

/* What the kernel gave it, as a mapped block. */
static void test_given(void)
{
    static _Alignas(16) char memory[64];
    Code *code = load("checked");
    Orders orders = { .what = WRITE_8, .address = memory };

    CHECK(code_add_memory(code, memory, 8, true) == OK);
    CHECK(run(code, answer, &orders).reason == CODE_FINISHED && memory[0] == 1);
    orders.address = memory + 4; /* half of it is outside */
    CHECK(run(code, answer, &orders).reason == CODE_CRASHED);
    code_remove_memory(code, memory);
    CHECK(code_add_memory(code, memory, 8, false) == OK);
    orders = (Orders){ .what = READ_8, .address = memory };
    CHECK(run(code, answer, &orders).reason == CODE_FINISHED);
    orders.what = WRITE_8;
    CHECK(run(code, answer, &orders).reason == CODE_CRASHED);
    code_remove_memory(code, memory);
    orders.what = READ_8;
    CHECK(run(code, answer, &orders).reason == CODE_CRASHED);
    code_unload(code);
}

/* As without the checks. */
static void test_null(void)
{
    CodeEnd end = run_checked(WRITE_4, NULL);

    check_crashed(&end, "write to 0x0", "write_4, checked.c:");
    end = run_checked(READ_8, NULL);
    check_crashed(&end, "read from 0x0", "read_8, checked.c:");
}

/* The checks use the program's stack. */
static void test_little_stack(void)
{
    CodeEnd end = run_checked(FILL_STACK, NULL);

    CHECK(end.reason == CODE_CRASHED);
    CHECK(starts_with(end.what, "write to 0x"));
    CHECK(starts_with(end.where, "fill_stack, checked.c:"));

    for (long left = 16; left <= 1024; left += 16) {
        end = run_checked(LEAVE_STACK, (void *)left);
        CHECK(end.reason == CODE_CRASHED);
        CHECK(starts_with(end.what, "write to 0x"));
        CHECK(starts_with(end.where, "leave_stack, checked.c:"));
    }
    CHECK(outside == 7);
}

/* At many different moments, most of them inside a check. */
static void test_stop(void)
{
    Code *code = load("checked");

    for (int i = 0; i < 100; i++) {
        Orders orders = { .what = WRITE_FOREVER };
        Running r;

        start_running(&r, code, answer, &orders);
        while (!atomic_load(&orders.started))
            thread_sleep(1);
        thread_sleep((uint32_t)i % 5);
        CHECK(!atomic_load(&r.over));

        uint64_t start_us = time_now_us();
        code_stop(r.thread);
        CHECK(finish(&r).reason == CODE_STOPPED);
        CHECK(time_now_us() - start_us < SOON_US);
    }
    code_unload(code);
}

void kernel_main(void)
{
    test_outside();
    test_sizes();
    test_edges();
    test_other_program();
    test_no_false_alarm();
    test_given();
    test_null();
    test_little_stack();
    test_stop();
    test_end();
}
