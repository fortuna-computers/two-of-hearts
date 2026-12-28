/* Programs on the board: files that are damaged, the instructions' cache, and the two stacks. */
#include <elf.h>

#include "kernel.h"
#include "log.h"
#include "nano.h"
#include "running.h"

#define FRAME 512

/* ---- Files ---- */

static CodeStatus try_load(const void *file, size_t size)
{
    Code *code = NULL;
    CodeStatus status = code_load("test", file, size, &code);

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

        same += code->base == base;
        base = code->base;
        code_run(code, NULL, NULL, &end);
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

/* ---- Several programs at once, that calculate with floating point ---- */

#define PROGRAMS 3
#define CALLS 200

typedef struct {
    int calls;
    atomic_int wrong;
} Calculation;

static long check_calculation(void *context, long number, const long args[6])
{
    Calculation *c = context;
    unsigned sum = 1;
    float fraction = 1;

    for (long i = 0; i < args[0]; i++) {
        sum = sum * 1103515245 + 12345;
        fraction = fraction / 2 + 1;
    }
    if (number != c->calls || (unsigned)args[1] != sum || args[2] != (long)(fraction * 1000000))
        atomic_fetch_add(&c->wrong, 1);
    return ++c->calls < CALLS ? 5 + c->calls % 7 * 3000 : 0;
}

static void test_together(void)
{
    static Running running[PROGRAMS];
    static Calculation calculations[PROGRAMS];
    static ThreadInfo list[32];
    Code *codes[PROGRAMS];

    for (int i = 0; i < PROGRAMS; i++) {
        codes[i] = load("calculate");
        start_running(&running[i], codes[i], check_calculation, &calculations[i]);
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
        code_run(answer, NULL, NULL, &end);
        check_finished(end, 42);
        code_run(loop, r->handler, NULL, &end);
        CHECK(end.reason == CODE_STOPPED);
        code_stop(thread_self());
        code_run(answer, NULL, NULL, &end);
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

    r = (Running){ .owner = thread_self(), .handler = stop_myself };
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
    test_together();
    test_same_thread();
    measure_call();
    test_end();
}
