/* Pausing programs. Those that never call the kernel are in stuck.c. */
#include "kernel.h"
#include "running.h"

#define TIMES 1000

/* What calculate.c is doing, as seen from its calls. */
typedef struct {
    long length;      /* of its next calculations */
    atomic_int calls; /* so far */
    atomic_bool enough;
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
    if (number != atomic_load(&c->calls) || (unsigned)args[1] != sum ||
        args[2] != (long)(fraction * 1000000))
        atomic_fetch_add(&c->wrong, 1);
    atomic_fetch_add(&c->calls, 1);
    return atomic_load(&c->enough) ? 0 : c->length;
}

static void wait_calls(Calculation *c, int more)
{
    int wanted = atomic_load(&c->calls) + more;

    while (atomic_load(&c->calls) < wanted)
        thread_sleep(1);
}

static void finish_calculation(Running *r, Calculation *c)
{
    atomic_store(&c->enough, true);
    CodeEnd end = finish(r);
    CHECK(end.reason == CODE_FINISHED);
    CHECK(end.result == atomic_load(&c->calls));
    CHECK(atomic_load(&c->wrong) == 0);
}

/* A call that was running when the pause came may still end, on a busy PC some time later. */
static void check_still(Calculation *c)
{
    uint64_t start_us = time_now_us();
    int calls;

    do {
        calls = atomic_load(&c->calls);
        thread_sleep(100);
    } while (atomic_load(&c->calls) != calls && time_now_us() - start_us < SOON_US);
    CHECK(atomic_load(&c->calls) == calls);
}

static void test_pause(void)
{
    Code *code = load("calculate");
    Calculation c = { .length = 100 };
    Running r;

    start_running(&r, code, check_calculation, &c);
    wait_calls(&c, 1);
    code_pause(r.thread);
    check_still(&c);
    code_pause(r.thread); /* twice is as once */
    check_still(&c);
    code_resume(r.thread);
    wait_calls(&c, 10);
    code_resume(r.thread); /* not paused */
    wait_calls(&c, 10);
    finish_calculation(&r, &c);
    code_unload(code);
}

static void pause_often(long length)
{
    Code *code = load("calculate");
    Calculation c = { .length = length };
    Running r;

    start_running(&r, code, check_calculation, &c);
    for (int i = 0; i < TIMES; i++) {
        code_pause(r.thread);
        code_resume(r.thread);
    }
    wait_calls(&c, 2);
    finish_calculation(&r, &c);
    code_unload(code);
}

/* The other order: a pause just after code_resume must stop it again. */
static void test_pause_again(void)
{
    Code *code = load("calculate");
    Calculation c = { .length = 1 };
    Running r;

    start_running(&r, code, check_calculation, &c);
    wait_calls(&c, 1);
    code_pause(r.thread);
    for (int i = 0; i < 20; i++) {
        for (int j = 0; j < 50; j++) {
            code_resume(r.thread);
            code_pause(r.thread);
        }
        thread_sleep(1); /* the last call ends */
        int calls = atomic_load(&c.calls);
        thread_sleep(3);
        CHECK(atomic_load(&c.calls) - calls <= 1);
    }
    check_still(&c);
    code_resume(r.thread);
    finish_calculation(&r, &c);
    code_unload(code);
}

static void test_stop_paused(void)
{
    Code *code = load("calculate");

    for (int i = 0; i < 50; i++) {
        Calculation c = { .length = 100 };
        Running r;

        start_running(&r, code, check_calculation, &c);
        wait_calls(&c, 1);
        code_pause(r.thread);
        code_stop(r.thread);
        CHECK(finish(&r).reason == CODE_STOPPED);
    }
    code_unload(code);
}

/* ---- The next program of a thread ---- */

typedef struct {
    Code *code;
    atomic_bool go, over;
    CodeEnd end;
} Later;

static void run_later(void *arg)
{
    Later *later = arg;

    while (!atomic_load(&later->go))
        thread_sleep(1);
    code_run(later->code, &(CodeRun){ 0 }, &later->end);
    atomic_store(&later->over, true);
}

static void test_pause_before_start(void)
{
    Later later = { .code = load("answer") };
    Thread *t = thread_create("later", run_later, &later, 65536, PRIORITY_NORMAL);

    CHECK(t != NULL);
    if (!t)
        test_end();
    code_pause(t);
    atomic_store(&later.go, true);
    thread_sleep(50);
    CHECK(!atomic_load(&later.over));
    code_resume(t);
    while (!atomic_load(&later.over))
        thread_sleep(1);
    CHECK(later.end.reason == CODE_FINISHED && later.end.result == 42);
    code_unload(later.code);
}

/* ---- */

/* code_pause takes no wake from the thread that calls it. */
static void test_wake_kept(void)
{
    Code *code = load("calculate");
    Calculation c = { .length = 100000 };
    Running r;

    start_running(&r, code, check_calculation, &c);
    wait_calls(&c, 1);
    thread_wake(thread_self());
    code_pause(r.thread);
    CHECK(thread_sleep(0));
    code_resume(r.thread);
    finish_calculation(&r, &c);
    code_unload(code);
}

typedef struct {
    atomic_bool go, leaving; /* the first call */
    atomic_int calls;
    atomic_bool woken; /* the second one found the wake */
} Wake;

static long wait_for_go(void *context, long number, const long args[6])
{
    Wake *w = context;

    (void)number;
    (void)args;
    int call = atomic_fetch_add(&w->calls, 1) + 1;
    if (call == 1) {
        while (!atomic_load(&w->go))
            thread_sleep(1);
        atomic_store(&w->leaving, true);
    } else if (call == 2) {
        atomic_store(&w->woken, thread_sleep(0));
    }
    return 0;
}

/* A wake of the paused thread doesn't end the pause, and its next thread_sleep gets it. */
static void test_wake_while_paused(void)
{
    Code *code = load("call-loop");
    Wake w = { 0 };
    Running r;

    start_running(&r, code, wait_for_go, &w);
    while (atomic_load(&w.calls) == 0)
        thread_sleep(1);
    code_pause(r.thread);
    atomic_store(&w.go, true);
    while (!atomic_load(&w.leaving))
        thread_sleep(1);
    thread_sleep(20);
    thread_wake(r.thread);
    thread_sleep(50);
    CHECK(atomic_load(&w.calls) == 1);
    code_resume(r.thread);
    while (atomic_load(&w.calls) < 3)
        thread_sleep(1);
    CHECK(atomic_load(&w.woken));
    code_stop(r.thread);
    CHECK(finish(&r).reason == CODE_STOPPED);
    code_unload(code);
}

void kernel_main(void)
{
    test_pause();
    pause_often(1);      /* nearly always in a call, or on its way */
    pause_often(100000); /* nearly always calculating */
    test_pause_again();
    test_stop_paused();
    test_pause_before_start();
    test_wake_kept();
    test_wake_while_paused();
    test_end();
}
