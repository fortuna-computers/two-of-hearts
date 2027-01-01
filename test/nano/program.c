/* Programs on the board: files that are damaged, the instructions' cache, the two stacks, and crashes
 * that depend on them. */
#include <elf.h>

#include "calculation.h"
#include "kernel.h"
#include "log.h"
#include "nano.h"
#include "running.h"

#define FRAME 512

/* ---- Files ---- */

static CodeStatus try_load(const void *file, size_t size)
{
    Code *code = NULL;
    CodeStatus status = code_load(&(CodeFile){ .name = "test", .content = file, .size = size }, 1, &code);

    CHECK((status == CODE_OK) == (code != NULL));
    if (code)
        code_unload(code);
    return status;
}

static void test_other_machines(void)
{
    static const uint16_t machines[] = { EM_X86_64, EM_ARM, EM_XTENSA };
    size_t size;
    Elf32_Ehdr *header = program_file("answer", &size);

    for (size_t i = 0; i < sizeof machines / sizeof machines[0]; i++) {
        header->e_machine = machines[i];
        CHECK(try_load(header, size) == CODE_OTHER_PLATFORM);
    }
    mem_free(header);
}

/* No answer is wrong here, but none may crash the kernel or keep memory. */
static void test_damaged(void)
{
    size_t size;
    uint8_t *file = program_file("answer", &size); /* a small one: it is loaded 10,000 times */
    size_t headers = sizeof(Elf32_Ehdr) + ((Elf32_Ehdr *)file)->e_phnum * sizeof(Elf32_Phdr);
    size_t before = mem_free_size();
    unsigned loaded = 0;

    for (size_t cut = 0; cut < size; cut++)
        loaded += try_load(file, cut) == CODE_OK;
    CHECK(loaded > 0 && loaded < size); /* the end has only what debuggers need */
    for (size_t i = 0; i < headers; i++) {
        static const uint8_t changes[] = { 0x01, 0x10, 0x80, 0xff };

        for (size_t j = 0; j < sizeof changes; j++) {
            file[i] ^= changes[j];
            try_load(file, size);
            file[i] ^= changes[j];
        }
    }
    CHECK(try_load(file, size) == CODE_OK);
    CHECK(mem_free_size() == before);
    mem_free(file);
}

/* The tables that the loader follows, one word at a time: its answer may be anything too. */
static void test_damaged_tables(void)
{
    size_t size;
    uint8_t *file = program_file("memory", &size);
    size_t before = mem_free_size();

    for (size_t at = sizeof(Elf32_Ehdr); at + 4 <= size && at < 0x540; at += 4) {
        static const uint32_t words[] = { 0, 0x7fffffff, 0xffffffff };
        uint32_t right;

        memcpy(&right, file + at, 4);
        for (size_t j = 0; j < sizeof words / sizeof words[0]; j++) {
            memcpy(file + at, &words[j], 4);
            try_load(file, size);
        }
        memcpy(file + at, &right, 4);
    }
    CHECK(mem_free_size() == before);
    mem_free(file);
}

/* ---- Two programs in turn at the same address ---- */

/* In one thread: the stack of a new one could take the place of the last program. */
static void run_in_turn(void *arg)
{
    static const struct {
        const char *name;
        int result;
    } programs[] = { { "answer", 42 }, { "negative", -7 } };
    Running *r = arg;
    uintptr_t base = 0;
    int same = 0;
    CodeEnd end;

    for (int i = 0; i < 40; i++) {
        Code *code = load(programs[i % 2].name);

        same += code->parts[0].base == base;
        base = code->parts[0].base;
        code_run(code, &(CodeRun){ 0 }, &end);
        check_finished(end, programs[i % 2].result);
        code_unload(code);
    }
    CHECK(same > 20); /* or this tested nothing */
    atomic_store(&r->over, true);
    thread_wake(r->owner);
}

static void test_cache(void)
{
    static Running r;

    r = (Running){ .owner = thread_self() };
    CHECK(thread_create("in turn", run_in_turn, &r, 65536, PRIORITY_NORMAL) != NULL);
    while (!atomic_load(&r.over))
        thread_sleep(FOREVER);
}

/* ---- The stacks ---- */

typedef struct {
    size_t stack_left; /* the program's, in the call */
    long result;
} Call;

static int use_stack(int bytes)
{
    volatile char used[FRAME];

    used[0] = (char)bytes;
    return bytes > FRAME ? use_stack(bytes - FRAME) + used[0] : used[0];
}

/* 12 KB of the kernel's stack, with another thread running in between. */
static long use_12_kb(void *context, long number, const long args[6])
{
    const Thread *t = thread_self();
    size_t left = t->program.program_sp - t->program.program.low;
    Call *call = context;

    (void)number;
    (void)args;
    if (left < call->stack_left)
        call->stack_left = left;
    CHECK(!atomic_load(&t->program.in_program));
    use_stack(12 * 1024 - FRAME);
    thread_sleep(1);
    return left > 1500; /* go on? */
}

static void test_full_stack(void)
{
    Code *code = load("deep");
    Call call = { .stack_left = SIZE_MAX };

    CodeEnd end = run(code, use_12_kb, &call);
    CHECK(end.reason == CODE_FINISHED && end.result > 100);
    CHECK(call.stack_left <= 1500);
    size_t used = code_kernel_stack_used(code);
    CHECK(used >= 12 * 1024 - FRAME && used < KERNEL_STACK_SIZE - 512);
    log_info("test", "%u bytes of the program's stack left, %u of the kernel's used",
             (unsigned)call.stack_left, (unsigned)used);
    code_unload(code);
}

/* A real call: the log, with its formatting. */
static long write_log(void *context, long number, const long args[6])
{
    (void)context;
    (void)args;
    log_info("test", "call %ld, %f", number, 1.5);
    return 0;
}

static void test_log_stack(void)
{
    Code *code = load("call");

    check_finished(run(code, write_log, NULL), 0);
    log_info("test", "a line of the log used %u bytes of the kernel's stack",
             (unsigned)code_kernel_stack_used(code));
    code_unload(code);
}

/* ---- Crashes ---- */

static void check_what(CodeEnd end, const char *what)
{
    CHECK(end.reason == CODE_CRASHED);
    CHECK(strcmp(end.what, what) == 0);
    CHECK(strncmp(end.where, "position 0x", 11) == 0);
    if (atomic_load(&test_failures) > 0)
        log_info("test", "ended with %d: %s | %s", (int)end.reason, end.what, end.where);
}

static long answer_100(void *context, long number, const long args[6])
{
    (void)context;
    (void)number;
    (void)args;
    return 100;
}

static void test_many_crashes(void)
{
    static const char *const names[] = { "bad-write", "overflow", "null-call", "calculate-crash" };
    size_t before = 0;

    for (int i = 0; i < 204; i++) {
        Code *code = load(names[i % 4]);

        CHECK(run(code, answer_100, NULL).reason == CODE_CRASHED);
        code_unload(code);
        if (i == 3) { /* each new thread frees the one before */
            threads_free_ended();
            before = mem_free_size();
        }
    }
    threads_free_ended();
    CHECK(mem_free_size() == before);
}

static long answer_0(void *context, long number, const long args[6])
{
    (void)context;
    (void)number;
    (void)args;
    return 0;
}

static void test_overflows(void)
{
    Code *big = load("big-overflow"), *calls = load("call-overflow");

    check_what(run(big, NULL, NULL), "stack overflow");
    for (int i = 0; i < 20; i++)
        check_what(run(calls, answer_0, NULL), "stack overflow");
    code_unload(big);
    code_unload(calls);
}

/* Leads stack-edge to where at most `wanted` bytes of its stack are below sp. */
typedef struct {
    long wanted;
    long left;  /* how many they are: the compiler may take a little more than asked */
    bool write; /* then to the lowest bytes of the stack */
} Edge;

static long lead_to_edge(void *context, long number, const long args[6])
{
    Edge *edge = context;
    long left = args[0] - (long)thread_self()->program.program.low;

    if (number == 1)
        return left > edge->wanted ? left - edge->wanted : 0;
    edge->left = left;
    return edge->write ? left : 0;
}

static atomic_bool others_over;

static void wake_often(void *arg)
{
    (void)arg;
    while (!atomic_load(&others_over))
        thread_sleep(1);
    atomic_store(&others_over, false);
}

/* From then on many an interrupt changes to another thread. */
static void start_others(void)
{
    CHECK(thread_create("others", wake_often, NULL, 4096, PRIORITY_NORMAL) != NULL);
}

static void stop_others(void)
{
    atomic_store(&others_over, true);
    while (atomic_load(&others_over))
        thread_sleep(1);
}

#if PROTECT_PROGRAMS
/* An interrupt comes with almost nothing of the stack left. It needs none of it, so the program goes
 * on, until it is stopped. */
static void test_edge(void)
{
    Code *code = load("stack-edge");
    Running r;

    start_others();
    for (long wanted = 128; wanted >= 64; wanted -= 16) { /* its calls need the rest */
        Edge edge = { .wanted = wanted, .left = -1 };

        start_running(&r, code, lead_to_edge, &edge);
        thread_sleep(20);
        CHECK(edge.left >= 0 && edge.left <= wanted);
        code_stop(r.thread);
        CHECK(finish(&r).reason == CODE_STOPPED);
    }
    stop_others();
    code_unload(code);
}

#else
/* An interrupt comes with less of the stack left than it needs. */
static void test_edge(void)
{
    Code *code = load("stack-edge");

    for (int others = 0; others < 2; others++) {
        if (others)
            start_others();
        int in_reach = 0; /* the call was possible, and the next interrupt passes the end */

        for (long wanted = 0; wanted < 128; wanted += 16) { /* from 128 on it never ends */
            Edge edge = { .wanted = wanted, .left = -1 };

            check_what(run(code, lead_to_edge, &edge), "stack overflow");
            in_reach += edge.left >= 0 && edge.left < 128;
        }
        CHECK(in_reach >= 4);
    }
    stop_others();
    code_unload(code);
}

/* It writes to the lowest bytes of its stack, and sp never passes the end. FreeRTOS notices it at the
 * next change of thread. */
static void test_full_to_the_end(void)
{
    Code *code = load("stack-edge");
    Edge edge = { .wanted = 1024, .write = true };

    start_others();
    check_what(run(code, lead_to_edge, &edge), "stack overflow");
    stop_others();
    CHECK(edge.left >= 512); /* or an interrupt may have passed the end */
    code_unload(code);
}
#endif

/* ---- Several programs at once, that calculate with floating point ---- */

#define PROGRAMS 3
#define CALLS 200

static void test_together(void)
{
    static Running running[PROGRAMS];
    static Calculation calculations[PROGRAMS];
    static ThreadInfo list[32];
    Code *codes[PROGRAMS];

    for (int i = 0; i < PROGRAMS; i++) {
        codes[i] = load("calculate");
        calculations[i] = (Calculation){ .wanted = CALLS };
        start_running(&running[i], codes[i], check_calculation, &calculations[i]);
    }
    /* Crashes must change nothing for them. */
    for (int i = 0; i < 20; i++) {
        Code *code = load("calculate-crash");

        check_what(run(code, answer_100, NULL), "write to 0x8");
        code_unload(code);
    }
    size_t count = threads_list(list, 32), found = 0;
    for (size_t i = 0; i < count && i < 32; i++)
        if (strcmp(list[i].name, "program") == 0) {
            CHECK(list[i].stack == 65536 && list[i].stack_used < 8192);
            found++;
        }
    CHECK(found == PROGRAMS);
    for (int i = 0; i < PROGRAMS; i++) {
        check_finished(finish(&running[i]), CALLS);
        CHECK(atomic_load(&calculations[i].wrong) == 0);
        code_unload(codes[i]);
    }
}

/* ---- One thread, many programs ---- */

static void run_again(void *arg)
{
    Running *r = arg;
    Code *answer = load("answer"), *loop = load("call-loop");
    CodeEnd end;

    for (int i = 0; i < 200; i++) {
        code_run(answer, &(CodeRun){ 0 }, &end);
        check_finished(end, 42);
        code_run(loop, &(CodeRun){ .handler = r->run.handler }, &end);
        CHECK(end.reason == CODE_STOPPED);
        code_stop(thread_self());
        code_run(answer, &(CodeRun){ 0 }, &end);
        CHECK(end.reason == CODE_STOPPED);
    }
    code_unload(answer);
    code_unload(loop);
    atomic_store(&r->over, true);
    thread_wake(r->owner);
}

static long stop_myself(void *context, long number, const long args[6])
{
    (void)context;
    (void)number;
    (void)args;
    code_stop(thread_self());
    return 0;
}

static void test_same_thread(void)
{
    static Running r;

    r = (Running){ .owner = thread_self(), .run.handler = stop_myself };
    CHECK(thread_create("again", run_again, &r, 65536, PRIORITY_NORMAL) != NULL);
    while (!atomic_load(&r.over))
        thread_sleep(FOREVER);
}

/* Only for the log. */
static long do_nothing(void *context, long number, const long args[6])
{
    (void)number;
    (void)args;
    return ++*(int *)context < 10000;
}

static void measure_call(void)
{
    Code *code = load("repeat");
    int calls = 0;
    uint64_t start = time_now_us();

    check_finished(run(code, do_nothing, &calls), 0);
    uint64_t took = time_now_us() - start;
    log_info("test", "%d calls to the kernel: %u us", calls, (unsigned)took);
    code_unload(code);
}

void kernel_main(void)
{
    test_other_machines();
    test_damaged();
    test_damaged_tables();
    test_cache();
    test_full_stack();
    test_log_stack();
    test_many_crashes();
    test_overflows();
    test_edge();
#if !PROTECT_PROGRAMS /* with it, all of the stack is the program's */
    test_full_to_the_end();
#endif
    test_together();
    test_same_thread();
    measure_call();
    test_end();
}
