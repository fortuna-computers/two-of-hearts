// Can the processor keep a program inside its own memory, and what does it cost? A small program
// (program.S) runs in user mode, where it may touch only what areas.c gives it. The answers go to
// the log, and in design.md "Memory of a program".
// It takes about 90 s: make log T=protection WAIT=110
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "areas.h"
#include "esp_attr.h"
#include "esp_cache.h"
#include "esp_cpu.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "hal/assist_debug_ll.h"
#include "hal/cache_ll.h"
#include "offsets.h"
#include "riscv/csr.h"
#include "soc/clic_reg.h"
#include "soc/gpio_reg.h"
#include "soc/hp_peri_pms_reg.h"
#include "soc/lp_system_reg.h"
#include "soc/soc.h"
#include "traps.h"

#define PAGE 128 // the smallest area
#define STACK_SIZE 16384
// Of a thread's stack: where FreeRTOS saves the floating-point registers, then the program's part,
// then the kernel's.
#define STACK_LOW 2048
#define STACK_HIGH 8192
#define VARIABLES_SIZE 1024
#define WORK_IDF_SECONDS 10
#define WORK_SECONDS 60
#define TIMES 100000

#define FAULT_CODE 1
#define FAULT_INSTRUCTION 2
#define FAULT_READ 5
#define FAULT_WRITE 7

extern const uint8_t program_start[], program_end[];

static TaskHandle_t main_task;
static StaticTask_t tcbs[PROGRAMS];
static DRAM_ATTR _Alignas(PAGE) uint8_t stacks[PROGRAMS][STACK_SIZE];
static uint32_t orders[PROGRAMS][4];
static void (*kernel_job[PROGRAMS])(void); // instead of the program, when there is one
static bool all_ok = true;

static void verdict(bool ok, const char *what)
{
    printf("  %s: %s\n", ok ? "ok" : "FAILED", what);
    all_ok = all_ok && ok;
}

// ---- The programs ----

static void program_thread(void *arg)
{
    const int n = (int)arg;

    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (kernel_job[n] != NULL)
            kernel_job[n]();
        else
            run_in_user_mode(&programs[n], orders[n][0], orders[n][1], orders[n][2], orders[n][3]);
        xTaskNotifyGive(main_task);
    }
}

static bool load_program(int n)
{
    program_t *p = &programs[n];
    const size_t code_size = program_end - program_start;
    const size_t size = code_size + VARIABLES_SIZE;
    uint8_t *block = heap_caps_aligned_calloc(PAGE, 1, size, MALLOC_CAP_SPIRAM);

    if (block == NULL)
        return false;
    memcpy(block, program_start, code_size);
    if (esp_cache_msync(block, size, ESP_CACHE_MSYNC_FLAG_DIR_C2M) != ESP_OK ||
        esp_cache_msync(block, size,
                        ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_TYPE_INST) != ESP_OK)
        return false;
    p->code = block;
    p->variables = (uint32_t *)(block + code_size);
    p->stack_end = (uint32_t)stacks[n] + STACK_HIGH;
    p->mode = MSTATUS_MPP_BITS; // the kernel's
    p->areas = areas_make(block, p->variables, block + size, stacks[n] + STACK_LOW,
                          stacks[n] + STACK_HIGH);
    p->task = xTaskCreateStaticPinnedToCore(program_thread, n == 0 ? "program 0" : "program 1",
                                            STACK_SIZE, (void *)n, 2, stacks[n], &tcbs[n], 0);
    return p->task != NULL;
}

static void start(int n, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3)
{
    memcpy(orders[n], (uint32_t[]){a0, a1, a2, a3}, sizeof orders[n]);
    xTaskNotifyGive(programs[n].task);
}

static bool wait_end(int seconds)
{
    return ulTaskNotifyTake(pdFALSE, pdMS_TO_TICKS(seconds * 1000)) != 0;
}

// Runs program 0 until it ends.
static const program_t *run(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3)
{
    start(0, a0, a1, a2, a3);
    if (!wait_end(5)) {
        printf("RESULT: a program did not end, operation %" PRIu32 "\n", a0);
        for (;;)
            vTaskDelay(portMAX_DELAY);
    }
    return &programs[0];
}

static void describe_end(const program_t *p)
{
    if (p->overflow)
        printf("the guard of the stack, pc 0x%08" PRIx32, p->pc);
    else if (p->cause == CAUSE_ECALL)
        printf("no fault, returned 0x%08" PRIx32, p->value);
    else
        printf("cause %" PRIu32 ", address 0x%08" PRIx32 ", pc 0x%08" PRIx32, p->cause, p->value,
               p->pc);
}

// ---- 1. The list ----

static void print_entries(const char *title, const entry_t entries[PMP_ENTRIES])
{
    static const char *const kinds[] = {"off", "TOR", "NA4", "NAPOT"};

    printf("%s\n", title);
    for (int i = 0; i < PMP_ENTRIES; i++) {
        const uint8_t rule = entries[i].rule;
        if (rule == 0 && entries[i].address == 0)
            continue;
        printf("  %2d %-5s %c%c%c%s 0x%08" PRIx32 "\n", i, kinds[(rule >> 3) & 3],
               rule & PMP_R ? 'r' : '-', rule & PMP_W ? 'w' : '-', rule & PMP_X ? 'x' : '-',
               rule & PMP_L ? " locked" : "       ", entries[i].address);
    }
}

static entry_t entries_now[2][PMP_ENTRIES];

static void read_entries_task(void *arg)
{
    areas_read(entries_now[1]);
    xTaskNotifyGive(main_task);
    vTaskDelete(NULL);
}

static void show_list(void)
{
    areas_read(entries_now[0]);
    xTaskCreatePinnedToCore(read_entries_task, "entries", 4096, NULL, 5, NULL, 1);
    const bool other_core = wait_end(5);

    puts("1. The list of areas, and 2. the start with ours");
    print_entries("Core 0, from the bootloader:", areas_before[0]);
    print_entries("Core 1, from the bootloader:", areas_before[1]);
    print_entries("Core 0, ours:", entries_now[0]);
    print_entries("Core 1, ours:", entries_now[1]);
    verdict(other_core, "both cores run with our list");

    volatile uint32_t *psram = heap_caps_malloc(1 << 20, MALLOC_CAP_SPIRAM);
    bool right = psram != NULL;
    for (uint32_t i = 0; right && i < (1 << 18); i++)
        psram[i] = i * 2654435761u;
    for (uint32_t i = 0; right && i < (1 << 18); i++)
        right = psram[i] == i * 2654435761u;
    heap_caps_free((void *)psram);
    verdict(right, "1 MB of the PSRAM written and read");
}

// ---- 3. User mode ----

static void try_user_mode(void)
{
    puts("3. User mode");
    const program_t *p = run(OP_CALCULATE, 1234, 5678, 90);
    printf("  1234 * 5678 + 90: ");
    describe_end(p);
    puts("");
    verdict(p->cause == CAUSE_ECALL && p->value == 1234 * 5678 + 90, "in with mret, out with ecall");
    p = run(OP_HARDWARE_LOOP, 1000, 0, 0);
    printf("  a hardware loop of 1000 turns: ");
    describe_end(p);
    puts("");
    verdict(p->cause == CAUSE_ECALL && p->value == 1000, "hardware loops work");
}

// ---- 4. What must be refused ----

static DRAM_ATTR uint32_t kernel_variable = 0x12345678;

static void a_kernel_function(void)
{
    kernel_variable++;
}

// Tries one access, and says whether it was refused, at the right address.
static bool refused(const char *what, uint32_t op, uint32_t address)
{
    const program_t *p = run(op, address, 0xdeadbeef, 0);
    const uint32_t cause = op == OP_LOAD ? FAULT_READ : op == OP_STORE ? FAULT_WRITE : FAULT_CODE;
    const uint32_t where = op == OP_JUMP ? p->pc : p->value;
    const bool ok = p->cause == cause && where == address;

    printf("  %-8s %s, 0x%08" PRIx32 ": ", ok ? "refused" : "OPEN", what, address);
    describe_end(p);
    puts("");
    return ok;
}

static bool try_kernel_memory(void)
{
    uint32_t *heap_internal = heap_caps_malloc(64, MALLOC_CAP_INTERNAL);
    uint32_t *heap_psram = heap_caps_malloc(64, MALLOC_CAP_SPIRAM);
    const uint32_t variable = (uint32_t)&kernel_variable;
    const uint32_t own_stack = (uint32_t)stacks[0];
    bool ok = heap_internal != NULL && heap_psram != NULL;

    ok &= refused("read a kernel variable", OP_LOAD, variable);
    ok &= refused("write a kernel variable", OP_STORE, variable);
    ok &= refused("read it without the cache", OP_LOAD, CACHE_LL_L2MEM_NON_CACHE_ADDR(variable));
    ok &= refused("write it without the cache", OP_STORE, CACHE_LL_L2MEM_NON_CACHE_ADDR(variable));
    ok &= refused("read the internal heap", OP_LOAD, (uint32_t)heap_internal);
    ok &= refused("write the internal heap", OP_STORE, (uint32_t)heap_internal);
    ok &= refused("read the PSRAM heap", OP_LOAD, (uint32_t)heap_psram);
    ok &= refused("write the PSRAM heap", OP_STORE, (uint32_t)heap_psram);
    ok &= refused("write it without the cache", OP_STORE,
                  CACHE_LL_L2MEM_NON_CACHE_ADDR((uint32_t)heap_psram));
    ok &= refused("read the other program's variables", OP_LOAD, (uint32_t)programs[1].variables);
    ok &= refused("write the other program's variables", OP_STORE, (uint32_t)programs[1].variables);
    ok &= refused("write the other program's stack", OP_STORE, (uint32_t)stacks[1] + STACK_LOW);
    ok &= refused("jump into the other program", OP_JUMP, (uint32_t)programs[1].code);
    ok &= refused("write below its own stack", OP_STORE, own_stack + STACK_LOW - 4);
    ok &= refused("write above its own stack", OP_STORE, own_stack + STACK_HIGH);
    ok &= refused("read the kernel's code", OP_LOAD, (uint32_t)a_kernel_function & ~3u);
    ok &= refused("write the kernel's code", OP_STORE, (uint32_t)a_kernel_function & ~3u);
    ok &= refused("jump into the kernel", OP_JUMP, (uint32_t)a_kernel_function);
    ok &= refused("run its own variables", OP_JUMP, (uint32_t)programs[0].variables);
    ok &= refused("run its own stack", OP_JUMP, own_stack + STACK_LOW);
    ok &= refused("read the flash", OP_LOAD, SOC_IROM_LOW);
    ok &= refused("read the processor's own memory (SPM)", OP_LOAD, SOC_SPM_LOW);
    ok &= refused("read address 0", OP_LOAD, 0);
    ok &= refused("write address 0", OP_STORE, 0);

    const program_t *p = run(OP_SELF, 0, 0, 0);
    printf("  write its own code: ");
    describe_end(p);
    puts("");
    ok &= p->cause == FAULT_WRITE && p->value == (uint32_t)programs[0].code;

    p = run(OP_MSTATUS, 0, 0, 0);
    printf("  a machine-mode instruction: ");
    describe_end(p);
    puts("");
    ok &= p->cause == FAULT_INSTRUCTION;
    ok &= kernel_variable == 0x12345678;
    p = run(OP_CALCULATE, 2, 3, 4);
    ok &= p->cause == CAUSE_ECALL && p->value == 10;
    heap_caps_free(heap_internal);
    heap_caps_free(heap_psram);
    return ok;
}

// A register that the kernel can write and nobody uses: whether the program changes it, too.
static bool register_is_closed(const char *what, uint32_t address, uint32_t value)
{
    const uint32_t before = REG_READ(address);
    const bool read = refused(what, OP_LOAD, address);
    const program_t *p = run(OP_STORE, address, value, 0);
    const uint32_t after = REG_READ(address);

    REG_WRITE(address, before);
    printf("  %-8s write it, 0x%08" PRIx32 " -> 0x%08" PRIx32 ": ",
           after == before ? "refused" : "OPEN", before, after);
    describe_end(p);
    puts("");
    return read && after == before && p->cause == FAULT_WRITE;
}

static bool try_locked_areas(void)
{
    const uint32_t unused_line = CLIC_INT_CTRL_REG(47);
    bool ok = register_is_closed("read an interrupt's line", unused_line,
                                 REG_READ(unused_line) ^ 0xe0000000);
    ok &= register_is_closed("read the stack guard's module", ASSIST_DEBUG_CORE_0_AREA_PIF_1_MIN_REG,
                             0x5a5a5a5a);
    return ok;
}

static void try_refusals(void)
{
    puts("4. What a program must not touch");
    verdict(try_kernel_memory(), "memory and instructions");
    const bool peripherals = refused("read a peripheral", OP_LOAD, GPIO_OUT_REG) &
                             refused("write a peripheral", OP_STORE, GPIO_OUT_W1TS_REG) &
                             refused("read a low-power one", OP_LOAD, LP_SYSTEM_REG_LP_STORE0_REG);
    verdict(peripherals, "the registers of the peripherals");
    refused("read the ROM", OP_LOAD, SOC_IROM_MASK_LOW); // locked open, and it has no secrets

    // The bootloader locks these areas open on core 0. The interrupts' are closed to user mode anyway.
    puts("  The processor's own registers:");
    try_locked_areas();
    puts("  The same, after closing user mode's way to them in the module of permissions (PMS):");
    REG_CLR_BIT(PMS_CORE0_UM_HP_PERI_PMS_REG0_REG,
                PMS_CORE0_UM_TRACE0_ALLOW | PMS_CORE0_UM_TRACE1_ALLOW |
                    PMS_CORE0_UM_CPU_BUS_MON_ALLOW | PMS_CORE0_UM_L2MEM_MON_ALLOW |
                    PMS_CORE0_UM_SPM_MON_ALLOW | PMS_CORE0_UM_CACHE_ALLOW);
    verdict(try_locked_areas(), "the processor's own registers, with the PMS");
}

// ---- 5 and 6. Interrupts, changes of thread, floating point ----

static volatile bool working;
static volatile uint32_t kernel_turns, kernel_errors, timer_turns;

// A kernel thread above the programs, which calculates too and looks at its mode.
static void kernel_thread(void *arg)
{
    float sum = 3;

    while (working) {
        sum = sum / 2 + 1.5f;
        if (sum != 3 || (RV_READ_CSR(mstatus) & MSTATUS_MIE_BIT) == 0)
            kernel_errors++;
        kernel_turns++;
        vTaskDelay(1);
    }
    xTaskNotifyGive(main_task);
    vTaskDelete(NULL);
}

static void on_timer(void *arg)
{
    timer_turns++;
}

static void work(const char *vectors, int seconds)
{
    esp_timer_handle_t timer;
    const esp_timer_create_args_t timer_args = {.callback = on_timer, .name = "noise"};

    printf("5 and 6. Two programs with floating point and a kernel thread, %d s, %s vectors\n",
           seconds, vectors);
    kernel_turns = kernel_errors = timer_turns = switches = 0;
    working = true;
    for (int i = 0; i < PROGRAMS; i++) {
        memset(programs[i].variables, 0, VARIABLES_SIZE);
        start(i, OP_WORK, (uint32_t)programs[i].variables, 1000 * (i + 1), 0);
    }
    xTaskCreatePinnedToCore(kernel_thread, "kernel", 4096, NULL, 3, NULL, 0);
    ESP_ERROR_CHECK(esp_timer_create(&timer_args, &timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(timer, 217)); // never in step with the tick
    vTaskDelay(pdMS_TO_TICKS(seconds * 1000));
    esp_timer_stop(timer);
    esp_timer_delete(timer);
    working = false;
    for (int i = 0; i < PROGRAMS; i++)
        programs[i].variables[0] = 1;
    bool ok = true;
    for (int i = 0; i < PROGRAMS + 1; i++)
        ok &= wait_end(5);
    for (int i = 0; i < PROGRAMS; i++) {
        printf("  program %d: %" PRIu32 " turns, ", i, programs[i].variables[1]);
        describe_end(&programs[i]);
        puts("");
        ok &= programs[i].cause == CAUSE_ECALL && programs[i].value == 0 &&
              programs[i].variables[1] > 1000;
    }
    printf("  kernel: %" PRIu32 " turns, %" PRIu32 " errors; %" PRIu32 " timer calls, %" PRIu32
           " changes to a program's thread\n",
           kernel_turns, kernel_errors, timer_turns, switches);
    ok &= kernel_errors == 0 && kernel_turns > 0 && heap_caps_check_integrity_all(true);
    verdict(ok, "nothing damaged");
}

// ---- 7. Wild registers ----

#define VICTIM_WORDS 2048
#define PATTERN 0xa5a5a5a5
static DRAM_ATTR _Alignas(16) uint32_t victim[VICTIM_WORDS];

static int damage(const char *what, uint32_t op, uint32_t address, uint32_t turns)
{
    for (int i = 0; i < VICTIM_WORDS; i++)
        victim[i] = PATTERN;
    const program_t *p = run(op, address, turns, 0);
    int damaged = 0;
    for (int i = 0; i < VICTIM_WORDS; i++)
        damaged += victim[i] != PATTERN;
    printf("  %s: ", what);
    describe_end(p);
    printf("; %d bytes of the kernel's memory damaged\n", damaged * 4);
    return damaged;
}

static void try_wild_registers(bool ours)
{
    const uint32_t middle = (uint32_t)&victim[VICTIM_WORDS / 2];

    printf("7. Wild registers, %s vectors\n", ours ? "our" : "IDF's");
    const int damaged = damage("sp in kernel memory", OP_WILD_SP, middle, 0);
    if (!ours)
        return; // the others would stop the computer: nothing can be saved there
    verdict(damaged == 0, "a wild sp damages nothing");
    damage("sp = 0", OP_WILD_SP, 0, 0);
    damage("sp in the peripherals", OP_WILD_SP, SOC_PERIPHERAL_LOW + 0x1000, 0);
    const int by_gp = damage("gp and tp in kernel memory", OP_WILD_GP, middle, 40000000);
    const program_t *p = &programs[0];
    verdict(by_gp == 0 && p->cause == CAUSE_ECALL && p->value == 0,
            "a wild gp damages nothing, and the program keeps it");
    p = run(OP_CALCULATE, 5, 6, 7);
    verdict(p->value == 37, "the next program runs");
}

// ---- 8. Times ----

static double microseconds(uint32_t cycles)
{
    return (double)cycles / esp_rom_get_cpu_ticks_per_us() / TIMES;
}

static uint32_t job_cycles;
static DRAM_ATTR _Alignas(16) uint8_t other_stack[4096 + 32];
void call_with_other_stack(void *stack_end);

static void time_direct_calls(void)
{
    // FreeRTOS keeps a small table at the end of each stack; nothing here needs what is in it.
    const uint32_t before = esp_cpu_get_cycle_count();
    for (int i = 0; i < TIMES; i++)
        call_with_other_stack(other_stack + 4096);
    job_cycles = esp_cpu_get_cycle_count() - before;
}

static void time_user_calls(void)
{
    const uint32_t before = esp_cpu_get_cycle_count();
    run_in_user_mode(&programs[0], OP_CALLS, TIMES, 0, 0);
    job_cycles = esp_cpu_get_cycle_count() - before;
}

static void yield_often(void)
{
    for (int i = 0; i < TIMES / 2; i++)
        taskYIELD();
}

static double time_job(void (*job)(void))
{
    calls = 0;
    kernel_job[0] = job;
    run(0, 0, 0, 0);
    kernel_job[0] = NULL;
    verdict(calls == TIMES, "all calls arrived");
    return microseconds(job_cycles);
}

static double time_switches(bool with_areas)
{
    load_areas = with_areas;
    switches = 0;
    kernel_job[0] = kernel_job[1] = yield_often;
    vTaskSuspendAll(); // both must be ready before the first runs
    start(0, 0, 0, 0, 0);
    start(1, 0, 0, 0, 0);
    const uint32_t before = esp_cpu_get_cycle_count();
    xTaskResumeAll();
    wait_end(5);
    wait_end(5);
    const uint32_t cycles = esp_cpu_get_cycle_count() - before;
    kernel_job[0] = kernel_job[1] = NULL;
    load_areas = true;
    printf("  (%" PRIu32 " changes)\n", switches);
    return microseconds(cycles);
}

static void read_mseccfg(uint32_t unused)
{
    RV_READ_CSR(0x747);
}

static void write_word(uint32_t address)
{
    __asm__ volatile(".option push\n.option norvc\nlw t0, 0(%0)\nsw t0, 0(%0)\n.option pop"
                     : : "r"(address) : "t0", "memory");
}

// What it would take to keep the kernel's code safe from the kernel itself, as the OS does now.
static void try_lock(void)
{
    puts("After locking 64 KB of the kernel's code (read, run), as the OS does:");
    const uint32_t code = SOC_EXTRAM_LOW + 0x1000;
    const bool before = kernel_is_refused(write_word, code);
    areas_lock_kernel_code();
    const bool after = kernel_is_refused(write_word, code);
    printf("  the kernel writes there: %s before, %s after\n", before ? "refused" : "done",
           after ? "refused" : "done");
    refused("a program reads there", OP_LOAD, code);
    refused("a program jumps there", OP_JUMP, code);
    printf("  the register that makes locked areas the kernel's only (mseccfg): %s\n",
           kernel_is_refused(read_mseccfg, 0) ? "this chip doesn't have it" : "exists");
}

void app_main(void)
{
    main_task = xTaskGetCurrentTaskHandle();
    vTaskPrioritySet(NULL, 5);

    show_list();
    if (!load_program(0) || !load_program(1)) {
        puts("RESULT: no memory for the programs");
        return;
    }
    try_user_mode();
    try_refusals();
    work("IDF's", WORK_IDF_SECONDS);
    try_wild_registers(false);
    puts("8. Times, average of 100,000");
    printf("  a direct call that changes stacks: %.3f us\n", time_job(time_direct_calls));
    printf("  a call by ecall, IDF's vectors: %.3f us\n", time_job(time_user_calls));

    vectors_install(true);
    printf("  a call by ecall, our vectors: %.3f us\n", time_job(time_user_calls));
    const double without = time_switches(false), with = time_switches(true);
    printf("  a change of thread: %.3f us, and %.3f with the areas\n", without, with);
    try_wild_registers(true);
    verdict(try_kernel_memory(), "memory and instructions, with our vectors");
    work("our", WORK_SECONDS);
    try_lock();
    printf("RESULT: %s\n", all_ok ? "ok" : "not everything is ok, see FAILED above");
}
