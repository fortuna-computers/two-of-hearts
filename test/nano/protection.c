/* What a program can't touch: each try ends only the program, as a crash that names the address,
 * while another program goes on calculating. */
#include "calculation.h"
#include "hal/assist_debug_ll.h"
#include "hal/cache_ll.h"
#include "kernel.h"
#include "log.h"
#include "nano.h"
#include "programs/touch.h"
#include "soc/clic_reg.h"
#include "soc/gpio_reg.h"
#include "soc/soc.h"

#define VICTIM_WORDS 1024
#define VICTIM 0xa5a5a5a5

/* What is in the kernel itself, since a test isn't. */
extern Lock parts_lock;                                          /* a variable in the internal memory */
#define KERNEL_FUNCTION ((uintptr_t)start_empty_next)            /* it only writes a variable */
#define KERNEL_CONSTANT ((uintptr_t)error_text(ERROR_NO_MEMORY) & ~3u)

/* ---- One try ---- */

typedef struct {
    long operation;
    uintptr_t address;
    atomic_bool asked; /* it is about to do it */
    /* What the program told: where its own are. */
    uintptr_t variable, local, code;
} Touch;

static long tell(void *context, long number, const long args[6])
{
    Touch *touch = context;

    if (number == TOUCH_WHAT) {
        touch->variable = (uintptr_t)args[0];
        touch->local = (uintptr_t)args[1];
        touch->code = (uintptr_t)args[2];
        return touch->operation;
    }
    atomic_store(&touch->asked, true);
    return (long)touch->address;
}

static void check_refused(const char *name, Code *code, long operation, uintptr_t address)
{
    Touch touch = { .operation = operation, .address = address };
    CodeEnd end = run(code, tell, &touch);
    char what[40];
    bool in_program = operation != TOUCH_RUN;

    snprintf(what, sizeof what, "%s 0x%lx", operation == TOUCH_WRITE ? "write to" : "read from",
             (unsigned long)address);
    bool right = end.reason == CODE_CRASHED && strcmp(end.what, what) == 0 &&
                 strncmp(end.where, in_program ? "position 0x" : "code outside the program",
                         11) == 0;
    CHECK(right);
    if (!right)
        log_info("test", "%s, %s: ended with %d, %d: %s | %s", name, what, (int)end.reason,
                 end.result, end.what, end.where);
}

static void check_closed(const char *name, Code *code, uintptr_t address)
{
    check_refused(name, code, TOUCH_READ, address);
    check_refused(name, code, TOUCH_WRITE, address);
}

/* Where the memory of a program is, that isn't running. */
static Touch find_memory(Code *code)
{
    Touch touch = { .operation = TOUCH_NOTHING };

    check_finished(run(code, tell, &touch), TOUCH_VALUE);
    return touch;
}

/* ---- The tests ---- */

static void test_kernel_memory(Code *code)
{
    void *heap = mem_alloc(4096);
    uintptr_t variable = (uintptr_t)&parts_lock, function = KERNEL_FUNCTION & ~3u;
    Lock before = parts_lock;

    CHECK(heap != NULL);
    memset(heap, 7, 4096);
    check_closed("a variable", code, variable);
    check_closed("a variable without the cache", code, CACHE_LL_L2MEM_NON_CACHE_ADDR(variable));
    check_closed("the thread", code, (uintptr_t)thread_self());
    check_closed("the heap", code, (uintptr_t)heap);
    check_closed("the heap without the cache", code, CACHE_LL_L2MEM_NON_CACHE_ADDR((uintptr_t)heap));
    check_closed("the program's kernel's stack", code, (uintptr_t)code->kernel_stack + SPARE);
    check_closed("address 0", code, 0);
    check_closed("the flash", code, SOC_IROM_LOW);
    /* These it can read. */
    check_refused("the code", code, TOUCH_WRITE, function);
    check_refused("the code without the cache", code, TOUCH_WRITE,
                  CACHE_LL_L2MEM_NON_CACHE_ADDR(function));
    check_refused("a constant", code, TOUCH_WRITE, KERNEL_CONSTANT);
    check_refused("the internal code", code, TOUCH_WRITE, SOC_DIRAM_IRAM_LOW + 0x20000);
    check_refused("run the heap", code, TOUCH_RUN, (uintptr_t)heap);

    for (size_t i = 0; i < 4096; i++)
        CHECK(((uint8_t *)heap)[i] == 7);
    CHECK(memcmp(&parts_lock, &before, sizeof before) == 0);
    mem_free(heap);
}

/* It can run the kernel's code, but without the kernel's rights. */
static void test_kernel_function(Code *code)
{
    Touch touch = { .operation = TOUCH_RUN, .address = KERNEL_FUNCTION };
    CodeEnd end = run(code, tell, &touch);

    CHECK(end.reason == CODE_CRASHED);
    CHECK(strncmp(end.what, "write to 0x", 11) == 0);
    CHECK(strcmp(end.where, "code outside the program") == 0);
}

/* None may change, even if the program ends as it should. */
static void test_registers(Code *code)
{
    static const struct {
        const char *name;
        uintptr_t address;
    } registers[] = {
        { "a peripheral", GPIO_OUT1_W1TS_REG },
        { "the stack guard", ASSIST_DEBUG_CORE_0_AREA_PIF_1_MIN_REG },
        { "the interrupt controller", CLIC_INT_CTRL_REG(47) },
    };

    for (size_t i = 0; i < sizeof registers / sizeof registers[0]; i++) {
        uint32_t before = REG_READ(registers[i].address);

        check_closed(registers[i].name, code, registers[i].address);
        CHECK(REG_READ(registers[i].address) == before);
    }
}

static void test_other_program(Code *code, Code *other)
{
    Touch its = find_memory(other);

    check_closed("another's variable", code, its.variable);
    check_closed("another's code", code, its.code & ~3u);
    check_refused("run another's code", code, TOUCH_RUN, its.code);
    find_memory(other); /* its variable is still right */
}

static void test_own_memory(Code *code)
{
    Touch mine = find_memory(code);
    Touch write = { .operation = TOUCH_WRITE, .address = mine.variable };

    check_refused("its code", code, TOUCH_WRITE, mine.code & ~3u);
    check_refused("what only the loader writes", code, TOUCH_WRITE, code->variables - 4);
    check_refused("after its variables", code, TOUCH_WRITE, code->end);
    check_refused("run its stack", code, TOUCH_RUN, mine.local);
    /* Its variables can be run, as the libraries beside them: TOUCH_VALUE isn't an instruction. */
    CodeEnd end = run(code, tell, &(Touch){ .operation = TOUCH_RUN, .address = mine.variable });
    CHECK(end.reason == CODE_CRASHED && strcmp(end.what, "invalid instruction") == 0);
    check_finished(run(code, tell, &write), 0);
    CHECK(*(uint32_t *)mine.variable == 1);
    *(uint32_t *)mine.variable = TOUCH_VALUE;
}

static void test_mask_interrupts(Code *code)
{
    Touch touch = { .operation = TOUCH_MASK_INTERRUPTS };
    CodeEnd end = run(code, tell, &touch);

    CHECK(end.reason == CODE_CRASHED && strcmp(end.what, "invalid instruction") == 0);
}

/* sp, gp and tp in the kernel's memory, or where there is none, for many interrupts and changes of
 * thread. Nothing is saved there, and the program is stopped as any other. */
static void test_wild_registers(Code *code)
{
    uint32_t *victim = mem_alloc(VICTIM_WORDS * sizeof *victim);
    const uintptr_t places[] = { (uintptr_t)&victim[VICTIM_WORDS / 2], 0, SOC_PERIPHERAL_LOW + 4096 };

    CHECK(victim != NULL);
    memset(victim, VICTIM & 0xff, VICTIM_WORDS * sizeof *victim);
    for (size_t i = 0; i < sizeof places / sizeof places[0]; i++) {
        Touch touch = { .operation = TOUCH_WILD_REGISTERS, .address = places[i] };
        Running r;

        start_running(&r, code, tell, &touch);
        while (!atomic_load(&touch.asked))
            thread_sleep(1);
        for (int j = 0; j < 50; j++)
            thread_sleep(1);
        code_pause(r.thread);
        code_resume(r.thread);
        thread_sleep(5);
        CHECK(!atomic_load(&r.over));
        code_stop(r.thread);
        CHECK(finish(&r).reason == CODE_STOPPED);
    }
    for (size_t i = 0; i < VICTIM_WORDS; i++)
        CHECK(victim[i] == VICTIM);
    mem_free(victim);
}

/* Many KB past the end of the stack at once. */
static void test_far_overflow(void)
{
    Code *code = load("far-overflow");
    CodeEnd end = run(code, NULL, NULL);

    CHECK(end.reason == CODE_CRASHED && strcmp(end.what, "stack overflow") == 0);
    CHECK(strncmp(end.where, "position 0x", 11) == 0);
    code_unload(code);
}

void kernel_main(void)
{
    if (!PROTECT_PROGRAMS) {
        test_print("this kernel has no memory protection\n");
        test_end();
    }

    Code *code = load("touch"), *other = load("touch"), *calculate = load("calculate");
    Calculation calculation = { 0 };
    Running calculating;

    start_running(&calculating, calculate, check_calculation, &calculation);
    test_kernel_memory(code);
    test_kernel_function(code);
    test_registers(code);
    test_other_program(code, other);
    test_own_memory(code);
    test_mask_interrupts(code);
    test_wild_registers(code);
    test_far_overflow();

    int before = calculation.calls;
    thread_sleep(100);
    CHECK(calculation.calls > before);
    atomic_store(&calculation.enough, true);
    check_finished(finish(&calculating), calculation.calls);
    CHECK(atomic_load(&calculation.wrong) == 0);
    code_unload(calculate);
    code_unload(other);
    code_unload(code);
    test_end();
}
