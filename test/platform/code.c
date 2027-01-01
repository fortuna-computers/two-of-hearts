/* Loading and running programs, how they crash, and stops of those that call the kernel. The others
 * are in stuck.c. */
#include <limits.h>
#include <stdlib.h>

#include "../programs/touch.h"
#include "running.h"

/* Of an ELF file: how long its header is, and where the number of the processor starts. */
#define HEADER_SIZE (sizeof(long) == 4 ? 52 : 64)
#define MACHINE 18
#define OTHER_MACHINE 40 /* ARM, of 32 bits */

/* ---- Loading ---- */

static CodeStatus try_load(const void *file, size_t size)
{
    Code *code = NULL;
    CodeStatus status = code_load(&(CodeFile){ .name = "test", .content = file, .size = size }, 1, &code);

    CHECK((status == CODE_OK) == (code != NULL));
    if (code)
        code_unload(code);
    return status;
}

static void test_not_programs(void)
{
    static const char script[] = "#!/bin/sh\necho This is only a text, longer than a header of ELF.\n";
    size_t size;
    char *file = program_file("answer", &size);

    CHECK(try_load(file, size) == CODE_OK);
    CHECK(try_load(file, 0) == CODE_NOT_A_PROGRAM);
    CHECK(try_load(script, sizeof script) == CODE_NOT_A_PROGRAM);
    CHECK(try_load(file, 10) == CODE_NOT_A_PROGRAM);
    CHECK(try_load(file, HEADER_SIZE - 1) == CODE_NOT_A_PROGRAM);
    CHECK(try_load(file, HEADER_SIZE) == CODE_NOT_A_PROGRAM);
    CHECK(try_load(file, 700) == CODE_NOT_A_PROGRAM);
    /* Cut near the end, only what the loader doesn't need may be missing. No cut may crash. */
    for (size_t cut = 0; cut < size; cut += 97) {
        char *part = malloc(cut + 1); /* exact, so that reading past it can be noticed */
        memcpy(part, file, cut);
        CodeStatus status = try_load(part, cut);
        CHECK(status == CODE_NOT_A_PROGRAM || status == CODE_OK);
        free(part);
    }

    file[MACHINE] = OTHER_MACHINE;
    CHECK(try_load(file, size) == CODE_OTHER_PLATFORM);
    file[MACHINE] = 0;
    CHECK(try_load(file, size) == CODE_OTHER_PLATFORM);
    mem_free(file);

    file = program_file("answer", &size);
    int marks = 0;
    for (size_t i = 0; i + 12 <= size; i++)
        if (memcmp(file + i, "TwoOfHearts", 12) == 0) {
            file[i] = 'X';
            marks++;
        }
    CHECK(marks > 0);
    CHECK(try_load(file, size) == CODE_NOT_A_PROGRAM);
    mem_free(file);
}

static void test_undefined_function(void)
{
    size_t size;
    void *file = program_file("undefined", &size);

    CHECK(try_load(file, size) == CODE_NO_LIBRARY); /* the first one frees what threads that ended had */
    size_t before = mem_free_size();
    CHECK(try_load(file, size) == CODE_NO_LIBRARY);
    CHECK(mem_free_size() == before);
    mem_free(file);
}

static void test_too_big(void)
{
    size_t size;
    void *file = program_file("big", &size);

    CHECK(try_load(file, size) == CODE_NO_MEMORY); /* frees what threads that ended had */
    size_t before = mem_free_size();
    CHECK(try_load(file, size) == CODE_NO_MEMORY);
    CHECK(mem_free_size() == before);
    mem_free(file);
}

static void test_nothing_left_behind(void)
{
    size_t size;
    void *file = program_file("memory", &size);
    size_t before = mem_free_size();
    Code *code;

    CHECK(code_load(&(CodeFile){ .name = "memory", .content = file, .size = size }, 1, &code) == CODE_OK);
    CHECK(before - mem_free_size() >= 100000); /* its variables count */
    code_unload(code);
    for (int i = 0; i < 100; i++)
        CHECK(try_load(file, size) == CODE_OK);
    CHECK(mem_free_size() == before);
    mem_free(file);
}

/* ---- Running ---- */

static void test_results(void)
{
    Code *answer = load("answer"), *one = load("count"), *other = load("count");

    check_finished(run(answer, NULL, NULL), 42);
    check_finished(run(one, NULL, NULL), 11);
    check_finished(run(one, NULL, NULL), 12);
    check_finished(run(other, NULL, NULL), 11); /* another copy has its own variables */
    check_finished(run(one, NULL, NULL), 13);
    code_unload(one);
    check_finished(run(other, NULL, NULL), 12);
    code_unload(other);
    code_unload(answer);
}

static long check_arguments(void *context, long number, const long args[6])
{
    static const long expected[6] = { 1, -2, LONG_MAX, -4, 0, -6 };

    CHECK(number == -7);
    CHECK(memcmp(args, expected, sizeof expected) == 0);
    ++*(int *)context;
    return LONG_MIN;
}

static void test_gate(void)
{
    Code *code = load("arguments");
    int calls = 0;

    check_finished(run(code, check_arguments, &calls), 1);
    CHECK(calls == 1);
    code_unload(code);
}

static long answer_memory(void *context, long number, const long args[6])
{
    char mine;

    (void)number;
    CHECK(!code_owns_memory(context, 1, false)); /* the kernel's */
    CHECK(!code_owns_memory(thread_self(), 1, false));
    CHECK(code_owns_memory(&mine, 0, true));
    return code_owns_memory((const void *)args[0], (size_t)args[1], args[2] != 0);
}

static void test_memory(void)
{
    static int kernel_variable;
    Code *code = load("memory");

    check_finished(run(code, answer_memory, &kernel_variable), 0);
    code_unload(code);
}

/* ---- Memory that it was given ---- */

/* Is a program that touches what isn't its own refused? In the emulator, only by make test-memory, and
 * its test is test/pc/checks.c. */
#if defined ESP_PLATFORM && PROTECT_PROGRAMS
#define PROTECTED true
#define MOST_GIVEN 8
#else
#define PROTECTED false
#define MOST_GIVEN 40
#endif

typedef struct {
    Code *code;
    int operation;
    uint32_t *at;
    void (*in_call)(void); /* or NULL */
} Given;

static long tell_given(void *context, long number, const long args[6])
{
    Given *given = context;

    (void)args;
    if (number == TOUCH_WHAT)
        return given->operation;
    if (given->in_call)
        given->in_call();
    return (long)given->at;
}

static CodeEnd touch(Code *code, int operation, uint32_t *at)
{
    return run(code, tell_given, &(Given){ .operation = operation, .at = at });
}

static Code *touching;
static char *area;

static void give_and_take(void)
{
    enum { SIZE = 1000 };

    CHECK(!code_owns_memory(area, 1, false));
    CHECK(code_add_memory(touching, area, SIZE, false) == OK);
    CHECK(code_owns_memory(area, SIZE, false) && code_owns_memory(area + SIZE - 1, 1, false));
    CHECK(!code_owns_memory(area, 1, true) && !code_owns_memory(area + 1, SIZE, false));
    CHECK(!code_owns_memory(area + SIZE, 1, false) && !code_owns_memory(area - 1, 1, false));
    CHECK(code_add_memory(touching, area, SIZE, true) == OK && code_owns_memory(area, SIZE, true));
    code_remove_memory(touching, area);
    CHECK(code_owns_memory(area, SIZE, false));
    /* With other sizes: the largest counts until all are gone. */
    CHECK(code_add_memory(touching, area, 100, false) == OK && code_owns_memory(area, SIZE, false));
    code_remove_memory(touching, area);
    code_remove_memory(touching, area);
    CHECK(!code_owns_memory(area, 1, false));
    CHECK(code_add_memory(touching, area, 100, true) == OK && !code_owns_memory(area, SIZE, false));
    CHECK(code_add_memory(touching, area, SIZE, false) == OK && code_owns_memory(area, SIZE, true));
    code_remove_memory(touching, area);
    CHECK(code_owns_memory(area, SIZE, false));
    code_remove_memory(touching, area);
    CHECK(!code_owns_memory(area, 1, false));
    CHECK(code_add_memory(touching, area, SIZE, true) == OK); /* for the program */
}

static void test_given_memory(void)
{
    Code *other = load("touch");
    size_t size = 1000;

    touching = load("touch");
    area = mem_alloc_area(&size);
    CHECK(area != NULL && size >= 1000);
    check_finished(run(touching, tell_given, &(Given){ .operation = TOUCH_WRITE, .at = (uint32_t *)area,
                                                       .in_call = give_and_take }), 0);
    CHECK(*(uint32_t *)area == 1);
    if (PROTECTED) {
        CHECK(touch(other, TOUCH_READ, (uint32_t *)area).reason == CODE_CRASHED);
        CHECK(code_add_memory(other, area, 1000, false) == OK);
        CHECK(code_add_memory(other, area + 256, 1000, false) == ERROR_NO_MEMORY);
        check_finished(touch(other, TOUCH_READ, (uint32_t *)area), 1);
        CHECK(touch(other, TOUCH_WRITE, (uint32_t *)area).reason == CODE_CRASHED);
        CHECK(touch(touching, TOUCH_RUN, (uint32_t *)area).reason == CODE_CRASHED);
        /* A smaller size given later doesn't close the rest. */
        CHECK(code_add_memory(touching, area, 100, false) == OK);
        check_finished(touch(touching, TOUCH_WRITE, (uint32_t *)(area + 996)), 0);
        code_remove_memory(touching, area);
        code_remove_memory(touching, area);
        CHECK(touch(touching, TOUCH_WRITE, (uint32_t *)area).reason == CODE_CRASHED);
    }
    code_unload(other);
    code_unload(touching); /* the rest goes with it */
    mem_free(area);
}

static void test_many_given(void)
{
    static uint32_t *areas[MOST_GIVEN + 1];
    Code *code = load("touch");

    for (int i = 0; i <= MOST_GIVEN; i++) {
        size_t size = (size_t)40 << i % 8;

        areas[i] = mem_alloc_area(&size);
        CHECK(areas[i] != NULL);
        CHECK(code_add_memory(code, areas[i], (size_t)40 << i % 8, true) ==
              (i < MOST_GIVEN || !PROTECTED ? OK : ERROR_NO_MEMORY));
    }
    for (int i = 0; i < MOST_GIVEN; i++) {
        check_finished(touch(code, TOUCH_WRITE, areas[i]), 0);
        CHECK(*areas[i] == 1);
    }
    code_remove_memory(code, areas[2]);
    if (PROTECTED) {
        CHECK(touch(code, TOUCH_WRITE, areas[2]).reason == CODE_CRASHED);
        CHECK(code_add_memory(code, areas[MOST_GIVEN], 40, true) == OK);
    }
    check_finished(touch(code, TOUCH_WRITE, areas[MOST_GIVEN]), 0);
    code_unload(code);
    for (int i = 0; i <= MOST_GIVEN; i++)
        mem_free(areas[i]);
}

static long stop_myself(void *context, long number, const long args[6])
{
    (void)number;
    (void)args;
    ++*(int *)context;
    code_stop(thread_self());
    return 0;
}

static void test_stop_oneself(void)
{
    Code *code = load("call-loop");
    int calls = 0;

    CHECK(run(code, stop_myself, &calls).reason == CODE_STOPPED);
    CHECK(calls == 1);
    code_unload(code);
}

/* ---- What it finds in its stack ---- */

/* What a thread of 64 KB doesn't have for the program: the board's own part, and what the program
 * itself uses besides the bytes that it is asked to fill. */
#define NOT_TO_FILL 6656

typedef struct {
    size_t size;
    int written, calls;
} Bytes;

static void write_bytes(void *context, void *to)
{
    Bytes *bytes = context;
    uint8_t *at = to;

    for (size_t i = 0; i < bytes->size; i++)
        at[i] = (uint8_t)(7 * i + 1);
    bytes->written++;
}

static long look_at_bytes(void *context, long number, const long args[6])
{
    Bytes *bytes = context;
    const char *at = (const char *)args[0];

    bytes->calls++;
    if (number == 1) {
        CHECK((at != NULL) == (bytes->size > 0));
        CHECK((uintptr_t)at % 16 == 0);
        if (at) {
            CHECK(code_owns_memory(at, 1, true));
            CHECK(code_owns_memory(at + bytes->size - 1, 1, true));
            CHECK(code_owns_memory(at, bytes->size, true));
            CHECK(!code_owns_memory(at + (bytes->size + 15) / 16 * 16, 1, false));
        }
        return (long)bytes->size;
    }
    return number == 2 ? (long)(65536 - NOT_TO_FILL - bytes->size) : 0;
}

static CodeRun run_with(Bytes *bytes)
{
    return (CodeRun){ .handler = look_at_bytes, .context = bytes, .start_size = bytes->size,
                      .write_start = write_bytes };
}

static void test_start(void)
{
    static const size_t sizes[] = { 0, 1, 15, 16, 17, 1000, 16384 };
    Code *code = load("start-bytes");

    for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        Bytes bytes = { .size = sizes[i] };
        CodeRun with = run_with(&bytes);
        Running r;

        start_running_with(&r, code, &with);
        check_finished(finish(&r), 0);
        CHECK(bytes.written == (sizes[i] > 0) && bytes.calls == 3);
    }
    code_unload(code);
}

/* The program waits for a pause, or is stopped, around its first instruction. */
static void test_start_interrupted(void)
{
    Code *code = load("start-bytes");

    for (int i = 0; i < 1000; i++) {
        Bytes bytes = { .size = 200 };
        CodeRun with = run_with(&bytes);
        Running r;

        start_running_with(&r, code, &with);
        if (i % 4 > 0)
            code_pause(r.thread);
        if (i % 4 == 2)
            thread_sleep(1); /* it gets to where it waits */
        if (i % 4 == 3)
            code_stop(r.thread);
        code_resume(r.thread);
        if (i % 4 == 0)
            code_stop(r.thread);

        CodeEnd end = finish(&r);
        if (i % 4 == 1 || i % 4 == 2 || end.reason == CODE_FINISHED)
            check_finished(end, 0);
        else
            CHECK(end.reason == CODE_STOPPED);
    }
    code_unload(code);
}

/* ---- Crashes ---- */

/* The board leaves the names of the functions to the PC tool. */
#ifdef ESP_PLATFORM
#define WHERE(names) "position 0x"
#define OVERFLOW "stack overflow"
#else
#define WHERE(names) names
#define OVERFLOW "write to 0x"
#endif

static const struct {
    const char *name, *what, *where;
} crashes[] = {
    { "bad-write", "write to 0x8", WHERE("crash, bad-write.c:8") },
    { "bad-read", "read from 0x8", WHERE("crash, bad-read.c:8") },
    { "overflow", OVERFLOW, WHERE("use_all_stack, overflow.c:") },
    { "null-call", "read from 0x0", "code outside the program" },
    { "invalid", "invalid instruction", WHERE("main, invalid.c:4") },
};

static atomic_int calls;
static atomic_bool let_go;

/* Waits, in a call, for let_go. Wakes alone don't end it. */
static long wait_to_be_let_go(void *context, long number, const long args[6])
{
    (void)context;
    (void)number;
    (void)args;
    atomic_fetch_add(&calls, 1);
    while (!atomic_load(&let_go))
        thread_sleep(1);
    return 7;
}

static void wait_for_call(void)
{
    while (atomic_load(&calls) == 0)
        thread_sleep(1);
}

static void test_crashes(void)
{
    Code *code = load("call");
    Running other;

    atomic_store(&calls, 0);
    atomic_store(&let_go, false);
    start_running(&other, code, wait_to_be_let_go, NULL);
    wait_for_call();

    for (size_t i = 0; i < sizeof crashes / sizeof crashes[0]; i++)
        check_crash(crashes[i].name, crashes[i].what, crashes[i].where);

    atomic_store(&let_go, true);
    check_finished(finish(&other), 7);
    code_unload(code);
}

/* The same thread runs programs again after a crash and after a stop. */
static void run_several(void *arg)
{
    Running *r = arg;
    Code *bad = load("bad-write"), *overflow = load("overflow"), *answer = load("answer");
    CodeEnd end;

    for (int i = 0; i < 3; i++) {
        code_run(bad, &(CodeRun){ 0 }, &end);
        CHECK(end.reason == CODE_CRASHED);
        code_run(answer, &(CodeRun){ 0 }, &end);
        check_finished(end, 42);
        code_run(overflow, &(CodeRun){ 0 }, &end);
        CHECK(end.reason == CODE_CRASHED);
        code_stop(thread_self());
        code_stop(thread_self());
        code_run(answer, &(CodeRun){ 0 }, &end); /* both count as one */
        CHECK(end.reason == CODE_STOPPED);
    }
    code_run(answer, &(CodeRun){ 0 }, &end);
    check_finished(end, 42);
    code_unload(bad);
    code_unload(overflow);
    code_unload(answer);
    atomic_store(&r->over, true);
    thread_wake(r->owner);
}

static void test_same_thread(void)
{
    static Running r;

    r.owner = thread_self();
    CHECK(thread_create("several", run_several, &r, 65536, PRIORITY_NORMAL) != NULL);
    while (!atomic_load(&r.over))
        thread_sleep(FOREVER);
}

/* ---- Stops ---- */

/* As a call that waits will do: it ends when woken. */
static long wait_for_wake(void *context, long number, const long args[6])
{
    (void)context;
    (void)number;
    (void)args;
    atomic_fetch_add(&calls, 1);
    thread_sleep(FOREVER);
    return 0;
}

static void test_stop_in_call(void)
{
    Code *code = load("call");
    Running r;

    for (int stops = 1; stops <= 2; stops++) {
        atomic_store(&calls, 0);
        start_running(&r, code, wait_for_wake, NULL);
        wait_for_call();
        for (int i = 0; i < stops; i++)
            code_stop(r.thread);
        CHECK(finish(&r).reason == CODE_STOPPED);
    }
    code_unload(code);
}

/* Ignores the wake, as a call that is writing to the card would. */
static long take_200_ms(void *context, long number, const long args[6])
{
    uint64_t end = time_now_us() + 200000;

    (void)number;
    (void)args;
    atomic_fetch_add(&calls, 1);
    while (time_now_us() < end)
        thread_sleep(10);
    atomic_store((atomic_bool *)context, true);
    return 0;
}

static void test_call_ends_first(void)
{
    Code *code = load("call-loop");
    atomic_bool complete = false;
    Running r;

    atomic_store(&calls, 0);
    start_running(&r, code, take_200_ms, &complete);
    wait_for_call();
    code_stop(r.thread);
    CHECK(finish(&r).reason == CODE_STOPPED);
    CHECK(atomic_load(&complete));
    CHECK(atomic_load(&calls) == 1);
    code_unload(code);
}

static long take_no_time(void *context, long number, const long args[6])
{
    (void)context;
    (void)number;
    (void)args;
    return 0;
}

static void test_stop_before_start(void)
{
    Code *code = load("call-loop");
    Running r;

    /* The thread may or may not have reached code_run. */
    for (int i = 0; i < 100; i++) {
        start_running(&r, code, take_no_time, NULL);
        code_stop(r.thread);
        CHECK(finish(&r).reason == CODE_STOPPED);
    }
    code_unload(code);
}

static void test_stop_after_the_end(void)
{
    Code *code = load("answer");
    Running r;

    start_running(&r, code, NULL, NULL);
    while (!atomic_load(&r.over))
        thread_sleep(FOREVER);
    code_stop(r.thread);
    check_finished(finish(&r), 42);
    code_unload(code);
}

void kernel_main(void)
{
    test_not_programs();
    test_undefined_function();
    test_too_big();
    test_nothing_left_behind();
    test_results();
    test_gate();
    test_memory();
    test_given_memory();
    test_many_given();
    test_start();
    test_start_interrupted();
    test_stop_oneself();
    test_crashes();
    test_same_thread();
    test_stop_in_call();
    test_call_ends_first();
    test_stop_before_start();
    test_stop_after_the_end();
    test_end();
}
