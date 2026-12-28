/* Programs, what test/platform/code.c doesn't have: Linux's files, crashes and stops. What
 * ThreadSanitizer can't run is in stuck.c. */
#include <dirent.h>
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
    WAIT_SOON(memory_left() == before); /* the thread is still ending */
    CHECK(memory_left() == before);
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
    test_linux_files();
    test_nothing_left_behind();
    test_stack_counts();
    test_crashes();
    test_no_addr2line();
    test_same_thread();
    test_stop_in_call();
    test_call_ends_first();
    test_stop_before_start();
    test_stop_after_the_end();
    test_end();
}
