/* Several threads in one program. Main waits in a call meanwhile, and each test starts the others. */
#include "../programs/threads.h"
#include "running.h"

#define MANY 8
#define STACK 8192

#if defined ESP_PLATFORM && PROTECT_PROGRAMS
#define PROTECTED true
#else
#define PROTECTED false
#endif

/* ThreadSanitizer delays the signal that stops a thread until it calls the C library. */
#ifdef __SANITIZE_THREAD__
#define LOOP FUNCTION_CALLING_LOOP
#else
#define LOOP FUNCTION_LOOP
#endif

/* The program, with its main in a call until close_program. */
typedef struct {
    Running main;
    Code *code;
    long functions[FUNCTION_COUNT];
    atomic_uint *sum;
    int *local; /* of main, on its stack */
    atomic_bool ready, close;
    int *_Atomic question; /* main asks whether it is the program's, and then sets it to NULL */
    atomic_bool owned;     /* the answer */
} Program;

/* A further thread. */
typedef struct {
    Running running;
    atomic_int calls;
    atomic_long value;     /* of CALL_VALUE */
    int *_Atomic address;  /* of CALL_LOCAL, which waits until `go_on` */
    atomic_bool go_on;
} Further;

static long answer_main(void *context, long number, const long args[6])
{
    Program *program = context;

    CHECK(number == CALL_FUNCTIONS);
    CHECK(code_owns_memory((const void *)args[0], sizeof program->functions, false));
    memcpy(program->functions, (const void *)args[0], sizeof program->functions);
    program->sum = (atomic_uint *)args[1];
    program->local = (int *)args[2];
    atomic_store(&program->ready, true);
    while (!atomic_load(&program->close)) {
        int *address = atomic_load(&program->question);

        if (address) {
            atomic_store(&program->owned, code_owns_memory(address, sizeof *address, true));
            atomic_store(&program->question, NULL);
        }
        thread_sleep(1);
    }
    return 0;
}

static void open_program(Program *program)
{
    *program = (Program){ .code = load("threads") };
    start_running(&program->main, program->code, answer_main, program);
    WAIT_SOON(atomic_load(&program->ready));
    CHECK(atomic_load(&program->ready));
}

static void close_program(Program *program, int result)
{
    atomic_store(&program->close, true);
    check_finished(finish(&program->main), result);
    code_unload(program->code);
}

static long answer(void *context, long number, const long args[6])
{
    Further *further = context;

    atomic_fetch_add(&further->calls, 1);
    if (number == CALL_ADDED || number == CALL_BUFFER) {
        CHECK(code_owns_memory((const void *)args[0], sizeof(int), true));
    } else if (number == CALL_VALUE) {
        atomic_store(&further->value, args[0]);
    } else if (number == CALL_LOCAL) {
        atomic_store(&further->address, (int *)args[0]);
        while (!atomic_load(&further->go_on))
            thread_sleep(1);
    }
    return 0;
}

/* False: no thread. memory: where its stack is, or NULL. */
static bool try_start_on(Further *further, Code *code, void (*function)(void *), void *data, void *memory,
                         size_t stack)
{
    *further = (Further){ .running = {
        .code = code, .owner = thread_self(),
        .run = { .handler = answer, .context = further, .run = function, .data = data } } };
    further->running.thread = code_thread_create(code, "further", running_thread, &further->running, memory,
                                                 stack, PRIORITY_NORMAL);
    return further->running.thread != NULL;
}

static bool try_start(Further *further, Code *code, void (*function)(void *), void *data, size_t stack)
{
    return try_start_on(further, code, function, data, NULL, stack);
}

static void start(Further *further, const Program *program, int function, void *data)
{
    bool started = try_start(further, program->code, (void (*)(void *))program->functions[function], data,
                             STACK);
    CHECK(started);
    if (!started)
        test_end();
}

static void check_what(CodeEnd end, const char *what)
{
    CHECK(end.reason == CODE_CRASHED && strncmp(end.what, what, strlen(what)) == 0);
    if (strncmp(end.what, what, strlen(what)) != 0)
        printf("%d: %s | %s\n", (int)end.reason, end.what, end.where);
}

/* The stack of an overflow on the PC ends in an access, as for any thread. */
static const char *overflow_text(void)
{
#ifdef ESP_PLATFORM
    return "stack overflow";
#else
    return "write to 0x";
#endif
}

/* What the threads have in common is in the program: here in the kernel's memory it couldn't be. */
static void *shared_memory(Code *code, size_t size)
{
    size_t whole = size;
    void *memory = mem_alloc_area(&whole);

    CHECK(memory != NULL && code_add_memory(code, memory, size, true) == OK);
    memset(memory, 0, size);
    return memory;
}

static void test_together(void)
{
    enum { THREADS = MANY - 1, ROUNDS = 30000 }; /* and one area for the work */
    static Further threads[THREADS];
    static Program program;

    open_program(&program);
    ThreadWork *work = shared_memory(program.code, THREADS * sizeof *work);
    for (int i = 0; i < THREADS; i++) {
        work[i] = (ThreadWork){ .number = 10 * i, .rounds = ROUNDS };
        start(&threads[i], &program, FUNCTION_ADD, &work[i]);
    }
    for (int i = 0; i < THREADS; i++) {
        check_finished(finish(&threads[i].running), 0);
        CHECK(atomic_load(&threads[i].calls) == ROUNDS / 1000 + 1);
        CHECK(work[i].counted == ROUNDS);
        CHECK(work[i].fraction > 10 * i + 1.99f && work[i].fraction < 10 * i + 2.01f);
    }
    CHECK(atomic_load(program.sum) == THREADS * ROUNDS);
    close_program(&program, 0);
    mem_free(work);
}

/* It goes on: more than what one slice of time could explain isn't asked. */
static void check_counts(atomic_int *count)
{
    int before = atomic_load(count);

    WAIT_SOON(atomic_load(count) != before);
    CHECK(atomic_load(count) != before);
}

static void test_ends(void)
{
    static Further loops[3], bad;
    static Program program;

    open_program(&program);
    atomic_int *counts = shared_memory(program.code, 3 * sizeof *counts);
    for (int i = 0; i < 3; i++)
        start(&loops[i], &program, LOOP, &counts[i]);
    for (int i = 0; i < 3; i++)
        check_counts(&counts[i]);

    code_stop(loops[0].running.thread);
    CHECK(finish(&loops[0].running).reason == CODE_STOPPED);
    check_counts(&counts[1]);
    check_counts(&counts[2]);

    code_pause(loops[1].running.thread);
    int still = atomic_load(&counts[1]);
    check_counts(&counts[2]);
    thread_sleep(20);
    CHECK(atomic_load(&counts[1]) == still);
    code_resume(loops[1].running.thread);
    check_counts(&counts[1]);

    start(&bad, &program, FUNCTION_CRASH, NULL);
    check_what(finish(&bad.running), "write to 0x8");
    CHECK(atomic_load(&bad.calls) == 1);
    for (int i = 0; i < 3; i++) {
        start(&bad, &program, FUNCTION_OVERFLOW, NULL);
        check_what(finish(&bad.running), overflow_text());
    }
    check_counts(&counts[1]);
    check_counts(&counts[2]);

    for (int i = 1; i < 3; i++) {
        code_stop(loops[i].running.thread);
        CHECK(finish(&loops[i].running).reason == CODE_STOPPED);
    }
    close_program(&program, 0);
    mem_free(counts);
}

/* Main is over, crashed or not, while another thread goes on. */
static void test_without_main(void)
{
    static Further loop, late;
    static Program program;

    open_program(&program);
    atomic_int *count = shared_memory(program.code, sizeof *count);
    int *local = program.local;
    start(&loop, &program, LOOP, count);
    code_stop(program.main.thread);
    atomic_store(&program.close, true);
    CHECK(finish(&program.main).reason == CODE_STOPPED);
    check_counts(count);
    if (PROTECTED) { /* its stack isn't the program's any more */
        start(&late, &program, FUNCTION_WRITE, local);
        check_what(finish(&late.running), "write to 0x");
    }
    check_counts(count);
    code_stop(loop.running.thread);
    CHECK(finish(&loop.running).reason == CODE_STOPPED);
    code_unload(program.code);
    mem_free(count);
}

/* ---- Addresses in the stack of another thread ---- */

/* Asks in a call of main. Not of another thread: that one could get the memory that it asks about. */
static bool owned(Program *program, int *address)
{
    atomic_store(&program->question, address);
    WAIT_SOON(!atomic_load(&program->question));
    CHECK(!atomic_load(&program->question));
    return atomic_load(&program->owned);
}

static void test_other_stacks(void)
{
    static Further lends, writes;
    static Program program;

    open_program(&program);
    CHECK(owned(&program, program.local));
    start(&writes, &program, FUNCTION_BUFFER, program.local);
    check_finished(finish(&writes.running), 0);
    CHECK(atomic_load(&writes.calls) == 1);
    start(&writes, &program, FUNCTION_WRITE, program.local);
    check_finished(finish(&writes.running), 0);

    start(&lends, &program, FUNCTION_LEND, NULL);
    WAIT_SOON(atomic_load(&lends.address));
    int *address = atomic_load(&lends.address);
    CHECK(address != NULL);
    CHECK(owned(&program, address));
    CHECK(!owned(&program, (int *)&program)); /* the kernel's */
    start(&writes, &program, FUNCTION_WRITE, address);
    check_finished(finish(&writes.running), 0);
    /* What the kernel shows of its stack is the program's. */
    ThreadInfo info;
    CHECK(thread_info(lends.running.thread, &info) && info.stack >= STACK &&
          info.stack_used < info.stack);
#ifdef ESP_PLATFORM /* not its own, which is larger */
    CHECK(info.stack <= STACK + 256);
#endif
    atomic_store(&lends.go_on, true);
    check_finished(finish(&lends.running), 0);
    CHECK(atomic_load(&lends.value) == THREADS_WRITTEN);
    CHECK(!owned(&program, address));
    close_program(&program, THREADS_WRITTEN);
}

/* ---- A stack that the program gives ---- */

static void start_on(Further *further, const Program *program, int function, void *memory, size_t size)
{
    bool started = try_start_on(further, program->code, (void (*)(void *))program->functions[function], NULL,
                                memory, size);
    CHECK(started);
    if (!started)
        test_end();
}

static void test_given_stacks(void)
{
    enum { THREADS = 12, SIZE = 4096, WHOLE = THREADS * SIZE }; /* more than there are areas */
    static Further threads[THREADS], bad;
    static Program program;
    ThreadInfo info;

    open_program(&program);
    char *memory = shared_memory(program.code, WHOLE);
    for (int i = 0; i < THREADS; i++)
        start_on(&threads[i], &program, FUNCTION_LEND, memory + i * SIZE, SIZE);
    for (int i = 0; i < THREADS; i++) {
        WAIT_SOON(atomic_load(&threads[i].address));
        char *address = (char *)atomic_load(&threads[i].address);
        CHECK(address != NULL && owned(&program, (int *)address));
        CHECK(thread_info(threads[i].running.thread, &info) && info.stack_used < info.stack);
#ifdef ESP_PLATFORM /* the PC gives it another one */
        CHECK(address >= memory + i * SIZE && address < memory + (i + 1) * SIZE);
        CHECK(info.stack <= SIZE && info.stack_used > 0);
#endif
    }
    for (int i = 0; i < THREADS; i++) {
        atomic_store(&threads[i].go_on, true);
        check_finished(finish(&threads[i].running), 0);
        CHECK(atomic_load(&threads[i].value) == 5);
    }
    CHECK(owned(&program, (int *)memory)); /* it stays the program's */

    /* Through the memory below, or right out of it. */
    for (int i = 0; i < 2; i++) {
        start_on(&bad, &program, FUNCTION_OVERFLOW, memory + i * (WHOLE / 2), SIZE);
        check_what(finish(&bad.running), overflow_text());
    }
    start_on(&bad, &program, FUNCTION_CRASH, memory, SIZE);
    check_what(finish(&bad.running), "write to 0x8");

    /* Once it is over nothing touches it. */
    for (int i = 0; i < 100; i++) {
        start_on(&bad, &program, FUNCTION_TELL, memory, SIZE);
        check_finished(finish(&bad.running), 0);
        memset(memory, 0x5a, SIZE);
        thread_sleep(i % 2);
        for (int j = 0; j < SIZE; j++)
            if (memory[j] != 0x5a) {
                CHECK(!"the stack was used after its end");
                break;
            }
    }
    close_program(&program, 0);
    mem_free(memory);
}

/* ---- What it runs ---- */

static void test_functions(void)
{
    static int kernel_variable;
    static Further further;
    static Program program;

    open_program(&program);
    start(&further, &program, FUNCTION_TELL, NULL);
    check_finished(finish(&further.running), 0);
    CHECK(atomic_load(&further.calls) == 1 && atomic_load(&further.value) == 0);

    long tell = program.functions[FUNCTION_TELL];
    const long bad[] = { 8, (long)&kernel_variable, program.functions[FUNCTION_IN_VARIABLES],
#ifdef ESP_PLATFORM /* on a PC instructions may be there */
                         tell + 1,
#endif
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        char what[64];

        snprintf(what, sizeof what, "bad function 0x%lx", (unsigned long)bad[i]);
        CHECK(try_start(&further, program.code, (void (*)(void *))bad[i], NULL, STACK));
        CodeEnd end = finish(&further.running);
        CHECK(end.reason == CODE_CRASHED && strcmp(end.what, what) == 0 && end.where[0]);
        CHECK(atomic_load(&further.calls) == 0);
    }
    (void)tell;
    close_program(&program, 0);
}

/* ---- Many ---- */

static void test_too_many(void)
{
    enum { MOST = PROTECTED ? 8 : 63 };
    static Further threads[MOST + 1];
    static Program program;
    int started = 0;

    open_program(&program);
    while (started <= MOST && try_start(&threads[started], program.code,
                                        (void (*)(void *))program.functions[FUNCTION_LEND], NULL, 4096))
        started++;
#ifdef ESP_PLATFORM
    CHECK(started == (PROTECTED ? MOST : MOST + 1)); /* without protection only the memory limits them */
#else
    CHECK(started == MOST);
#endif
    for (int i = 0; i < started; i++)
        atomic_store(&threads[i].go_on, true);
    for (int i = 0; i < started; i++)
        check_finished(finish(&threads[i].running), 0);
    CHECK(try_start(&threads[0], program.code, (void (*)(void *))program.functions[FUNCTION_TELL], NULL,
                    4096)); /* there is a place again */
    check_finished(finish(&threads[0].running), 0);
    CHECK(!try_start(&threads[0], program.code, NULL, NULL, (size_t)1 << 30)); /* no memory */
    close_program(&program, 0);
}

static void wake_owner(void *owner)
{
    thread_wake(owner);
}

/* A thread that has ended is freed by itself, a moment later. */
static size_t settled_free(void)
{
    thread_sleep(5);
    /* On the board each new thread frees the ones before. */
    CHECK(thread_create("wakes", wake_owner, thread_self(), 4096, PRIORITY_NORMAL) != NULL);
    thread_sleep(FOREVER);
    thread_sleep(5);
    return mem_free_size();
}

static void test_start_and_end(void)
{
    static Further further;
    static Program program;

    open_program(&program);
    size_t before = 0;
    for (int i = 0; i < 1000; i++) {
        /* Some end by themselves, some crash, some are stopped at any moment. */
        static const int functions[] = { FUNCTION_TELL, FUNCTION_CRASH, FUNCTION_LEND, FUNCTION_TELL };

        if (i % 4 == 1 && i > 100) /* on the PC addr2line looks for the place of each crash */
            continue;
        start(&further, &program, functions[i % 4], NULL);
        if (i % 4 >= 2)
            code_stop(further.running.thread);
        atomic_store(&further.go_on, true);
        CodeEnd end = finish(&further.running);
        CHECK(end.reason == (i % 4 == 0 ? CODE_FINISHED : i % 4 == 1 ? CODE_CRASHED : CODE_STOPPED) ||
              i % 4 == 3);
        if (i == 7)
            before = settled_free();
    }
    CHECK(settled_free() == before);
    close_program(&program, 0);
}

static void test_memory_taken(void)
{
    static Further further;
    static Program program;

    open_program(&program);
    size_t before = settled_free();
    start(&further, &program, FUNCTION_LEND, NULL);
    WAIT_SOON(atomic_load(&further.address));
    size_t taken = before - mem_free_size();
    CHECK(taken >= STACK && taken < STACK + 24 * 1024); /* on the board also its own stack */
    atomic_store(&further.go_on, true);
    check_finished(finish(&further.running), 0);
    close_program(&program, 0);
}

void kernel_main(void)
{
    test_together();
    test_ends();
    test_without_main();
    test_other_stacks();
    test_given_stacks();
    test_functions();
    test_too_many();
    test_start_and_end();
    test_memory_taken();
    test_end();
}
