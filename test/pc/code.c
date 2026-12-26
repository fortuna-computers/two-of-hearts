/* Programs: loading, running, crashing and stopping them. Only the reading of their files and the
 * counting of descriptors are the PC's. What ThreadSanitizer can't run is in stuck.c. */
#include <dirent.h>
#include <elf.h>
#include <stdlib.h>

#include "kernel.h"
#include "running.h"

#define MB (1024 * 1024)

/* ---- Loading ---- */

/* The largest block that can be had now. */
static size_t memory_left(void)
{
    size_t fits = 0, too_much = 64 * MB;

    while (too_much - fits > 1) {
        size_t size = fits + (too_much - fits) / 2;
        void *p = mem_alloc(size);

        if (p)
            fits = size;
        else
            too_much = size;
        mem_free(p);
    }
    return fits;
}

static int open_files(void)
{
    DIR *folder = opendir("/proc/self/fd");
    int count = 0;

    CHECK(folder != NULL);
    while (folder && readdir(folder))
        count++;
    if (folder)
        closedir(folder);
    return count;
}

static CodeStatus try_load(const void *file, size_t size)
{
    Code *code = NULL;
    CodeStatus status = code_load("test", file, size, &code);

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
    CHECK(try_load(file, sizeof(Elf64_Ehdr) - 1) == CODE_NOT_A_PROGRAM);
    CHECK(try_load(file, sizeof(Elf64_Ehdr)) == CODE_NOT_A_PROGRAM);
    CHECK(try_load(file, 700) == CODE_NOT_A_PROGRAM);
    /* Cut near the end, only what the loader doesn't need may be missing. No cut may crash. */
    for (size_t cut = 0; cut < size; cut += 97) {
        char *part = malloc(cut + 1); /* exact, so that reading past it can be noticed */
        memcpy(part, file, cut);
        CodeStatus status = try_load(part, cut);
        CHECK(status == CODE_NOT_A_PROGRAM || status == CODE_OK);
        free(part);
    }

    ((Elf64_Ehdr *)file)->e_machine = EM_RISCV;
    CHECK(try_load(file, size) == CODE_OTHER_PLATFORM);
    ((Elf64_Ehdr *)file)->e_machine = EM_NONE;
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

/* Linux's own: this program, and a library. */
static void check_linux_file(const char *path)
{
    static char file[8 * MB];
    FILE *from = fopen(path, "re");

    CHECK(from != NULL);
    if (!from)
        return;
    size_t size = fread(file, 1, sizeof file, from);
    fclose(from);
    CHECK(size > 0 && size < sizeof file);
    CHECK(try_load(file, size) == CODE_NOT_A_PROGRAM);
}

static void find_library(char *path, size_t size)
{
    FILE *maps = fopen("/proc/self/maps", "re");
    char line[512];

    path[0] = '\0';
    while (maps && fgets(line, sizeof line, maps)) {
        char *start = strchr(line, '/');

        if (start && strstr(start, "/libc.so")) {
            start[strcspn(start, "\n")] = '\0';
            snprintf(path, size, "%s", start);
            break;
        }
    }
    if (maps)
        fclose(maps);
}

static void test_linux_files(void)
{
    char library[512];

    check_linux_file("/proc/self/exe");
    find_library(library, sizeof library);
    check_linux_file(library);
}

static void test_too_big(void)
{
    size_t before = memory_left();
    size_t size;
    void *file = program_file("big", &size);

    CHECK(try_load(file, size) == CODE_NO_MEMORY);
    mem_free(file);
    CHECK(memory_left() == before);
}

static void test_nothing_left_behind(void)
{
    size_t size;
    void *file = program_file("memory", &size);
    size_t before = memory_left();
    int files = open_files();
    Code *code;

    CHECK(code_load("memory", file, size, &code) == CODE_OK);
    CHECK(before - memory_left() >= 100000); /* its variables count */
    code_unload(code);
    for (int i = 0; i < 100; i++)
        CHECK(try_load(file, size) == CODE_OK);
    CHECK(memory_left() == before);
    CHECK(open_files() == files);
    mem_free(file);
}

/* A thread's stack counts too, as much as was asked for. */
static void test_stack_counts(void)
{
    size_t before = memory_left();
    Code *code = load("answer");
    Running r;

    CHECK(thread_create("big", running_thread, NULL, 33 * MB, PRIORITY_NORMAL) == NULL);
    size_t loaded = memory_left();
    start_running(&r, code, NULL, NULL);
    CHECK(memory_left() == loaded - 65536);
    finish(&r);
    code_unload(code);
    for (int i = 0; i < 1000 && memory_left() != before; i++)
        thread_sleep(1); /* the thread is still ending */
    CHECK(memory_left() == before);
}

/* ---- Running ---- */

static CodeEnd run(Code *code, GateHandler *handler, void *context)
{
    Running r;

    start_running(&r, code, handler, context);
    return finish(&r);
}

static void check_finished(CodeEnd end, int result)
{
    CHECK(end.reason == CODE_FINISHED);
    CHECK(end.result == result);
}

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
    static const long expected[6] = { 1, -2, 3000000000, -4, 0, -6 };

    CHECK(number == -7);
    CHECK(memcmp(args, expected, sizeof expected) == 0);
    ++*(int *)context;
    return -3000000000;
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

/* ---- Crashes ---- */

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

static void check_crash(const char *name, const char *what, const char *where)
{
    Code *code = load(name);
    CodeEnd end = run(code, NULL, NULL);

    CHECK(end.reason == CODE_CRASHED);
    CHECK(strncmp(end.what, what, strlen(what)) == 0);
    CHECK(strncmp(end.where, where, strlen(where)) == 0);
    if (atomic_load(&test_failures) > 0) {
        test_print(end.what);
        test_print(" | ");
        test_print(end.where);
        test_print("\n");
    }
    code_unload(code);
}

static void test_crashes(void)
{
    Code *code = load("call");
    Running other;
    int files = open_files();

    atomic_store(&calls, 0);
    atomic_store(&let_go, false);
    start_running(&other, code, wait_to_be_let_go, NULL);
    wait_for_call();

    check_crash("bad-write", "write to 0x8", "crash, bad-write.c:8");
    check_crash("bad-read", "read from 0x8", "crash, bad-read.c:8");
    check_crash("overflow", "write to 0x", "use_all_stack, overflow.c:");
    check_crash("null-call", "read from 0x0", "code outside the program");
    check_crash("invalid", "invalid instruction", "main, invalid.c:4");
    CHECK(open_files() == files);

    atomic_store(&let_go, true);
    check_finished(finish(&other), 7);
    code_unload(code);
}

static void test_no_addr2line(void)
{
    char *path = strdup(getenv("PATH"));

    setenv("PATH", "/nowhere", 1);
    check_crash("bad-write", "write to 0x8", "position 0x");
    setenv("PATH", path, 1);
    free(path);
}

/* The same thread runs programs again after a crash and after a stop. */
static void run_several(void *arg)
{
    Running *r = arg;
    Code *bad = load("bad-write"), *overflow = load("overflow"), *answer = load("answer");
    CodeEnd end;

    for (int i = 0; i < 3; i++) {
        code_run(bad, NULL, NULL, &end);
        CHECK(end.reason == CODE_CRASHED);
        code_run(answer, NULL, NULL, &end);
        check_finished(end, 42);
        code_run(overflow, NULL, NULL, &end);
        CHECK(end.reason == CODE_CRASHED);
        code_stop(thread_self());
        code_stop(thread_self());
        code_run(answer, NULL, NULL, &end); /* both count as one */
        CHECK(end.reason == CODE_STOPPED);
    }
    code_run(answer, NULL, NULL, &end);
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

static long stop_myself(void *context, long number, const long args[6])
{
    (void)context;
    (void)number;
    (void)args;
    atomic_fetch_add(&calls, 1);
    code_stop(thread_self());
    return 0;
}

static void test_stop_oneself(void)
{
    Code *code = load("call-loop");

    atomic_store(&calls, 0);
    CHECK(run(code, stop_myself, NULL).reason == CODE_STOPPED);
    CHECK(atomic_load(&calls) == 1);
    code_unload(code);
}

static void test_stop_before_start(void)
{
    Code *code = load("call-loop");
    Running r;

    /* The thread may or may not have reached code_run. */
    for (int i = 0; i < 100; i++) {
        start_running(&r, code, answer_memory, NULL);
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
    test_linux_files();
    test_too_big();
    test_nothing_left_behind();
    test_stack_counts();
    test_results();
    test_gate();
    test_memory();
    test_crashes();
    test_no_addr2line();
    test_same_thread();
    test_stop_in_call();
    test_call_ends_first();
    test_stop_oneself();
    test_stop_before_start();
    test_stop_after_the_end();
    test_end();
}
