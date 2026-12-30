/* Where a program's thread is in its code. After a crash: test/pc/crash.c. */
#include "../programs/position.h"
#include "running.h"

#define TIMES 200
#define STACK 8192
/* More than the function that calls the kernel has, in bytes. */
#define CALL_SIZE 256

/* ThreadSanitizer delays the signal that pauses a thread until it calls the C library. */
#ifdef __SANITIZE_THREAD__
#define SPIN_CALLS true
#else
#define SPIN_CALLS false
#endif

typedef struct {
    Running main;
    Code *code;
    PositionPlaces places;
    FillFunction *function; /* what main gets as the answer */
    atomic_bool ready, close; /* main waits in its call between the two */
} Program;

static long answer(void *context, long number, const long args[6])
{
    Program *program = context;

    if (number != CALL_PLACES)
        return 0;
    CHECK(code_owns_memory((const void *)args[0], sizeof program->places, false));
    program->places = *(const PositionPlaces *)args[0];
    atomic_store(&program->ready, true);
    while (!atomic_load(&program->close))
        thread_sleep(1);
    return (long)program->function;
}

static void open_program(Program *program, FillFunction *function)
{
    *program = (Program){ .code = load("position"), .function = function };
    start_running(&program->main, program->code, answer, program);
    WAIT_SOON(atomic_load(&program->ready));
    CHECK(atomic_load(&program->ready));
}

static void stop_program(Program *program)
{
    code_stop(program->main.thread);
    atomic_store(&program->close, true);
    CHECK(finish(&program->main).reason == CODE_STOPPED);
    code_unload(program->code);
}

static bool between(const Program *program, uintptr_t position, uintptr_t start, uintptr_t end)
{
    return position >= start - program->places.base && position < end - program->places.base;
}

static bool in_call(const Program *program, uintptr_t position)
{
    return between(program, position, program->places.call, program->places.call + CALL_SIZE);
}

static bool in_spin(const Program *program, uintptr_t position)
{
    return between(program, position, program->places.spin, program->places.spin_end) ||
           (SPIN_CALLS && in_call(program, position));
}

static void check_spins_paused(const Program *program, Thread *t)
{
    uintptr_t position = 0;

    code_pause(t);
    CHECK(thread_position(t, &position));
    CHECK(in_spin(program, position));
}

/* ---- Main: a call, and then a loop ---- */

static void test_none(void)
{
    uintptr_t position = 77;

    CHECK(!thread_position(thread_self(), &position)); /* one of the kernel */
    CHECK(position == 77);
}

static void test_call(void)
{
    Program program;
    uintptr_t position = 0, again = 0;

    open_program(&program, NULL);
    CHECK(thread_position(program.main.thread, &position));
    CHECK(in_call(&program, position));
    code_pause(program.main.thread);
    CHECK(thread_position(program.main.thread, &again) && again == position);

    /* The call ends, and the program doesn't go on: it is still there. */
    atomic_store(&program.close, true);
    thread_sleep(50);
    CHECK(thread_position(program.main.thread, &again) && again == position);
    stop_program(&program);
}

/* ---- A further thread, that main's call waits for ---- */

typedef struct {
    Running running;
    atomic_bool go;
} Further;

static void run_further(void *arg)
{
    Further *further = arg;

    while (!atomic_load(&further->go))
        thread_sleep(1);
    running_thread(&further->running);
}

static void start_further(Further *further, Program *program)
{
    void (*spin)(void *) = (void (*)(void *))program->places.spin;

    *further = (Further){ .running = {
        .code = program->code, .owner = thread_self(),
        .run = { .handler = answer, .context = program, .run = spin,
                 .data = SPIN_CALLS ? program : NULL } } };
    further->running.thread = code_thread_create(program->code, "further", run_further, further, STACK,
                                                 PRIORITY_NORMAL);
    CHECK(further->running.thread != NULL);
    if (!further->running.thread)
        test_end();
}

static void test_spin(void)
{
    Program program;
    Further further;
    uintptr_t position = 77;

    open_program(&program, NULL);
    start_further(&further, &program);
    Thread *t = further.running.thread;

    CHECK(!thread_position(t, &position) && position == 77); /* before code_run */
    code_pause(t);
    atomic_store(&further.go, true);
    WAIT_SOON(thread_position(t, &position));
    thread_sleep(20);
    CHECK(thread_position(t, &position));
    CHECK(position == program.places.spin - program.places.base); /* nothing has run yet */

    for (int i = 0; i < TIMES; i++) {
        code_resume(t);
        if (i % 10 == 0)
            thread_sleep(1);
        /* While it runs there may be no answer, but never a wrong one. */
        CHECK(!thread_position(t, &position) || in_spin(&program, position));
        check_spins_paused(&program, t);
    }
    uintptr_t again = 0;
    code_pause(t); /* twice is as once */
    CHECK(thread_position(t, &position) && thread_position(t, &again) && again == position);

    code_stop(t);
    WAIT_SOON(atomic_load(&further.running.over));
    position = 77;
    CHECK(!thread_position(t, &position) && position == 77); /* after code_run */
    CHECK(finish(&further.running).reason == CODE_STOPPED);
    stop_program(&program);
}

/* ---- In a function outside the program ---- */

/* Only in the emulator: with memory protection the board's programs can't call one. */
#ifndef ESP_PLATFORM
static void test_outside(void)
{
    Program program;
    uintptr_t position = 0;
    int found = 0;

    open_program(&program, memset);
    atomic_store(&program.close, true);
    for (int i = 0; i < TIMES; i++) {
        thread_sleep(1);
        code_pause(program.main.thread);
        if (thread_position(program.main.thread, &position)) {
            CHECK(between(&program, position, program.places.fill, program.places.fill_end) ||
                  in_call(&program, position)); /* it hasn't gone on yet */
            found += !in_call(&program, position);
        }
        code_resume(program.main.thread);
    }
    CHECK(found > 0);
    stop_program(&program);
}
#endif

void kernel_main(void)
{
    test_none();
    test_call();
    test_spin();
#ifndef ESP_PLATFORM
    test_outside();
#endif
    test_end();
}
