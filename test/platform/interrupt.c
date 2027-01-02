/* A function of the program that runs in the middle of its calculations. */
#include "../programs/interrupted.h"
#include "kernel.h"
#include "running.h"

/* The board leaves the names of the functions to the PC tool. There each interruption waits for the thread's next
 * turn, 1 ms or 2, so many of them are in test/nano/interrupt-program.c. */
#ifdef ESP_PLATFORM
#define MANY 500
#define TIMES 200
#define WHERE(name) "position 0x"
#define STACK_STEP 128u
#else
#define MANY 10000
#define TIMES 1000
#define WHERE(name) name
#define STACK_STEP 4096u
#endif

/* Whether this kernel has it. */
#if defined ESP_PLATFORM && !PROTECT_PROGRAMS
#define SUPPORTED false
#else
#define SUPPORTED true
#endif

#define WAIT_ANSWER 1234

/* What the test and one run of the program share. The test sets the first part before the program starts. */
typedef struct {
    bool no_function;      /* CALL_SET is ignored */
    atomic_int next;       /* what CALL_CALCULATED answers */
    atomic_int what;       /* what CALL_BEGUN answers */
    atomic_bool hold;      /* CALL_BEGUN waits while it is true */
    bool ask_when_left;    /* CALL_LEFT asks again */
    void (*in_calculated)(void); /* CALL_CALCULATED calls it once */

    void (*function)(void);
    atomic_int set, calculated, begun, ended, left, wrong;
    atomic_bool waiting, waited;

    Code *code;            /* of a further thread */
    Running further;
    atomic_bool further_ready;
    atomic_int further_begun;
    Thread *owner;
} Shared;

static Calculated long_one, short_one; /* what the calculations must give */

static void check_calculated(Shared *s, Calculated right, long sum, long fraction)
{
    if ((unsigned)sum != right.sum || fraction != fraction_of(right))
        atomic_fetch_add(&s->wrong, 1);
}

static long lowest_of_stack(uintptr_t address)
{
    uintptr_t lowest = address / STACK_STEP * STACK_STEP;

    while (code_owns_memory((const void *)(lowest - STACK_STEP), STACK_STEP, true))
        lowest -= STACK_STEP;
    return (long)lowest;
}

static void set_function(Shared *s, long function)
{
    s->function = (void (*)(void))function;
    if (!s->no_function)
        CHECK(code_set_interrupt(s->function) == OK);
}

static long answer_further(void *context, long number, const long args[6])
{
    Shared *s = context;

    if (number == CALL_FURTHER_SET) {
        CHECK(code_set_interrupt((void (*)(void))args[0]) == OK);
        atomic_store(&s->further_ready, true);
    } else if (number == CALL_FURTHER_CALCULATED) {
        check_calculated(s, long_one, args[0], args[1]);
        return atomic_load(&s->next);
    } else if (number == CALL_FURTHER_BEGUN) {
        check_calculated(s, short_one, args[1], args[2]);
        atomic_fetch_add(&s->further_begun, 1);
        thread_wake(s->owner);
    } else {
        atomic_fetch_add(&s->wrong, 1);
    }
    return 0;
}

static void run_further(Shared *s, long function)
{
    s->further = (Running){ .code = s->code, .owner = thread_self(),
                            .run = { .handler = answer_further, .context = s, .run = (void (*)(void *))function } };
    s->further.thread = code_thread_create(s->code, "further", running_thread, &s->further, NULL, 8192,
                                           PRIORITY_NORMAL);
    CHECK(s->further.thread != NULL);
    if (s->further.thread)
        CHECK(finish(&s->further).reason == CODE_FINISHED);
}

static long begin_interrupt(Shared *s, const long args[6])
{
    CHECK(args[0] == 1); /* never inside itself */
    check_calculated(s, short_one, args[1], args[2]);
    CHECK(!code_interrupt_waits());
    atomic_fetch_add(&s->begun, 1);
    thread_wake(s->owner);
    while (atomic_load(&s->hold))
        thread_sleep(1);
    CHECK(!code_interrupt_waits());
    return atomic_load(&s->what);
}

static long answer(void *context, long number, const long args[6])
{
    Shared *s = context;

    switch (number) {
    case CALL_SET:
        set_function(s, args[0]);
        atomic_fetch_add(&s->set, 1);
        thread_wake(s->owner);
        return 0;
    case CALL_CALCULATED:
        check_calculated(s, long_one, args[0], args[1]);
        if (s->in_calculated) {
            s->in_calculated();
            s->in_calculated = NULL;
        }
        atomic_fetch_add(&s->calculated, 1);
        return atomic_load(&s->next);
    case CALL_WAIT:
        atomic_store(&s->next, ORDER_FINISH);
        while (thread_sleep(0)) /* a wake of before */
            ;
        CHECK(!code_interrupt_waits());
        atomic_store(&s->waiting, true);
        while (!code_interrupt_waits())
            CHECK(thread_sleep(FOREVER));
        CHECK(atomic_load(&s->begun) == 0);
        return WAIT_ANSWER;
    case CALL_WAITED:
        CHECK(args[0] == WAIT_ANSWER && args[1] == 1);
        atomic_store(&s->waited, true);
        return 0;
    case CALL_OWNER_OF_STACK:
        return lowest_of_stack((uintptr_t)args[0]);
    case CALL_FURTHER:
        run_further(s, args[0]);
        return 0;
    case CALL_LEFT:
        CHECK(!code_interrupt_waits());
        if (s->ask_when_left && args[0] == TIMES) {
            CHECK(!code_interrupt(thread_self()));
            CHECK(!code_interrupt_waits());
        }
        return 0;
    case CALL_LEFT_AGAIN: /* what CALL_LEFT asked for hasn't run meanwhile */
        CHECK(atomic_load(&s->begun) == atomic_load(&s->left) + 1);
        atomic_fetch_add(&s->left, 1);
        thread_wake(s->owner);
        return 0;
    case CALL_BEGUN:
        return begin_interrupt(s, args);
    case CALL_ENDING:
        atomic_fetch_add(&s->ended, 1);
        return 0;
    default:
        atomic_fetch_add(&s->wrong, 1);
        return 0;
    }
}

/* Waits without the 1 ms of WAIT_SOON: the program wakes this thread. */
static void wait_for(atomic_int *count, int wanted)
{
    uint64_t start_us = time_now_us();

    while (atomic_load(count) < wanted && time_now_us() - start_us < SOON_US)
        thread_sleep(100);
    CHECK(atomic_load(count) >= wanted);
}

static Shared shared(void)
{
    return (Shared){ .next = ORDER_CALCULATE, .what = INTERRUPT_RETURN, .owner = thread_self() };
}

/* Until the program has given its function. */
static void start_program(Running *r, Code *code, Shared *s)
{
    s->code = code;
    start_running(r, code, answer, s);
    wait_for(&s->set, 1);
}

static void finish_program(Running *r, Shared *s, int times)
{
    atomic_store(&s->next, ORDER_FINISH);
    check_finished(finish(r), times);
    CHECK(atomic_load(&s->begun) == times);
    CHECK(atomic_load(&s->wrong) == 0);
}

/* ---- */

static void test_calculation(Code *code)
{
    Shared s = shared();
    Running r;

    start_program(&r, code, &s);
    for (int i = 1; i <= MANY && atomic_load(&test_failures) == 0; i++) {
        while (!code_interrupt(r.thread)) /* the function of before is about to return */
            thread_sleep(0);
        wait_for(&s.begun, i);
        wait_for(&s.ended, i - 1);
    }
    /* A request that found the last function still running has made it run once more. */
    WAIT_SOON(atomic_load(&s.ended) == atomic_load(&s.begun) && !code_interrupt_waits());
    atomic_store(&s.next, ORDER_FINISH);
    CodeEnd end = finish(&r);
    CHECK(end.reason == CODE_FINISHED && end.result == atomic_load(&s.begun));
    CHECK(atomic_load(&s.wrong) == 0);
}

static void test_asked_while_running(Code *code)
{
    Shared s = shared();
    Running r;

    atomic_store(&s.hold, true);
    start_program(&r, code, &s);
    CHECK(code_interrupt(r.thread));
    wait_for(&s.begun, 1);
    for (int i = 0; i < 100; i++)
        CHECK(!code_interrupt(r.thread));
    CHECK(atomic_load(&s.begun) == 1);
    atomic_store(&s.hold, false);
    wait_for(&s.begun, 2);
    int calculated = atomic_load(&s.calculated);
    WAIT_SOON(atomic_load(&s.calculated) >= calculated + 3);
    finish_program(&r, &s, 2);
}

static void test_longjmp(Code *code)
{
    Shared s = shared();
    Running r;

    atomic_store(&s.what, INTERRUPT_LEAVE);
    s.ask_when_left = true;
    start_program(&r, code, &s);
    for (int i = 1; i <= TIMES && atomic_load(&test_failures) == 0; i++) {
        wait_for(&s.set, i);
        CHECK(code_interrupt(r.thread));
        wait_for(&s.left, i);
    }
    /* The last one asked by itself before it gave the function again, which then ran at once. */
    wait_for(&s.left, TIMES + 1);
    wait_for(&s.set, TIMES + 2);
    finish_program(&r, &s, TIMES + 1);
}

static void test_waiting_call(Code *code)
{
    Shared s = shared();
    Running r;

    atomic_store(&s.next, ORDER_WAIT);
    start_program(&r, code, &s);
    WAIT_SOON(atomic_load(&s.waiting));
    CHECK(atomic_load(&s.waiting));
    thread_sleep(10);
    CHECK(code_interrupt(r.thread));
    finish_program(&r, &s, 1);
    CHECK(atomic_load(&s.waited));
}

static void test_paused(Code *code)
{
    Shared s = shared();
    Running r;

    start_program(&r, code, &s);
    code_pause(r.thread);
    CHECK(code_interrupt(r.thread));
    CHECK(code_interrupt(r.thread));
    thread_sleep(50);
    CHECK(atomic_load(&s.begun) == 0);
    atomic_store(&s.hold, true);
    code_resume(r.thread);
    wait_for(&s.begun, 1);

    /* A pause while the function runs. */
    code_pause(r.thread);
    CHECK(!code_interrupt(r.thread));
    atomic_store(&s.hold, false);
    thread_sleep(50);
    CHECK(atomic_load(&s.begun) == 1 && atomic_load(&s.ended) == 0);
    code_resume(r.thread);
    wait_for(&s.begun, 2);
    WAIT_SOON(atomic_load(&s.ended) == 2);
    finish_program(&r, &s, 2);
}

/* The two signals at nearly the same time, in both orders. */
static void test_pause_often(Code *code)
{
    Shared s = shared();
    Running r;

    start_program(&r, code, &s);
    for (int i = 0; i < TIMES; i++) {
        if (i % 2)
            code_interrupt(r.thread);
        code_pause(r.thread);
        int begun = atomic_load(&s.begun);
        if (i % 2 == 0)
            code_interrupt(r.thread);
        /* A call of the function that had begun before the pause may still count. */
        CHECK(atomic_load(&s.begun) <= begun + 1);
        code_resume(r.thread);
        if (i % 20 == 0) /* else it may never get a turn between two pauses */
            wait_for(&s.begun, begun + 1);
    }
    int begun = atomic_load(&s.begun);
    WAIT_SOON(code_interrupt(r.thread));
    wait_for(&s.begun, begun + 1);
    WAIT_SOON(atomic_load(&s.ended) == atomic_load(&s.begun));
    atomic_store(&s.next, ORDER_FINISH);
    CodeEnd end = finish(&r);
    CHECK(end.reason == CODE_FINISHED && end.result == atomic_load(&s.begun));
    CHECK(atomic_load(&s.wrong) == 0);
}

static void wait_us(unsigned us)
{
    uint64_t start_us = time_now_us();

    while (time_now_us() - start_us < us)
        ;
}

static void test_stop(Code *code)
{
    Running r;
    Shared held = shared(), paused = shared();

    /* While it runs. */
    atomic_store(&held.hold, true);
    start_program(&r, code, &held);
    CHECK(code_interrupt(r.thread));
    wait_for(&held.begun, 1);
    code_stop(r.thread);
    atomic_store(&held.hold, false);
    CHECK(finish(&r).reason == CODE_STOPPED);
    CHECK(atomic_load(&held.ended) == 0);

    /* Before it runs. */
    start_program(&r, code, &paused);
    code_pause(r.thread);
    CHECK(code_interrupt(r.thread));
    code_stop(r.thread);
    CHECK(finish(&r).reason == CODE_STOPPED);
    CHECK(atomic_load(&paused.begun) == 0);

    /* At any moment. */
    for (int i = 0; i < TIMES && atomic_load(&test_failures) == 0; i++) {
        Shared s = shared();
        uint8_t wait;

        random_bytes(&wait, sizeof wait);
        start_program(&r, code, &s);
        code_interrupt(r.thread);
        wait_us(wait % 64);
        code_stop(r.thread);
        code_interrupt(r.thread);
        CHECK(finish(&r).reason == CODE_STOPPED);
        CHECK(atomic_load(&s.wrong) == 0);
    }
}

static void test_crash(Code *code)
{
    Shared s = shared();
    Running r;

    atomic_store(&s.what, INTERRUPT_CRASH);
    start_program(&r, code, &s);
    CHECK(code_interrupt(r.thread));
    CodeEnd end = finish(&r);
    CHECK(end.reason == CODE_CRASHED);
    CHECK(strcmp(end.what, "write to 0x8") == 0);
    CHECK(strncmp(end.where, WHERE("crash_inside"), strlen(WHERE("crash_inside"))) == 0);
}

static void test_no_room(Code *code)
{
    Shared s = shared();
    Running r;

    atomic_store(&s.next, ORDER_FILL_STACK);
    start_program(&r, code, &s);
    /* Those that come before its stack is full find room. */
    WAIT_SOON((code_interrupt(r.thread), atomic_load(&r.over)));
    CHECK(atomic_load(&r.over));
    CodeEnd end = finish(&r);
    CHECK(end.reason == CODE_CRASHED);
    CHECK(strcmp(end.what, "stack overflow") == 0);
    CHECK(strncmp(end.where, WHERE("fill_stack"), strlen(WHERE("fill_stack"))) == 0);
}

/* ---- Without a function ---- */

static void take_back(void)
{
    CHECK(code_interrupt(thread_self()));
    CHECK(code_interrupt_waits());
    CHECK(code_set_interrupt(NULL) == OK);
    CHECK(!code_interrupt_waits());
    CHECK(!code_interrupt(thread_self()));
    CHECK(!code_interrupt_waits());
}

static void test_none(Code *code)
{
    Shared s = shared();
    Running r;

    s.in_calculated = take_back;
    start_program(&r, code, &s);
    WAIT_SOON(atomic_load(&s.calculated) >= 1);
    CHECK(!code_interrupt(r.thread));
    int calculated = atomic_load(&s.calculated);
    WAIT_SOON(atomic_load(&s.calculated) >= calculated + 3);
    finish_program(&r, &s, 0);
}

typedef struct {
    Code *code;
    Shared first, second;
    CodeEnd ends[2];
    atomic_bool over;
} Twice;

static void run_twice(void *arg)
{
    Twice *twice = arg;

    code_run(twice->code, &(CodeRun){ .handler = answer, .context = &twice->first }, &twice->ends[0]);
    CHECK(!code_interrupt(thread_self()));
    code_run(twice->code, &(CodeRun){ .handler = answer, .context = &twice->second }, &twice->ends[1]);
    atomic_store(&twice->over, true);
}

static void ask_without_function(void)
{
    CHECK(!code_interrupt(thread_self()));
}

static void test_next_run(Code *code)
{
    Twice twice = { .code = code, .first = shared(), .second = shared() };

    atomic_store(&twice.first.next, ORDER_FINISH);
    atomic_store(&twice.second.next, ORDER_FINISH);
    twice.second.no_function = true;
    twice.second.in_calculated = ask_without_function;
    CHECK(thread_create("twice", run_twice, &twice, 65536, PRIORITY_NORMAL) != NULL);
    WAIT_SOON(atomic_load(&twice.over));
    CHECK(atomic_load(&twice.over));
    check_finished(twice.ends[0], 0);
    check_finished(twice.ends[1], 0);
    CHECK(atomic_load(&twice.second.begun) == 0);
}

/* ---- */

/* The first thread is in a call meanwhile, and is asked while it is there; the further one calculates. */
static void test_further_thread(Code *code)
{
    Shared s = shared();
    Running r;

    atomic_store(&s.next, ORDER_FURTHER);
    start_program(&r, code, &s);
    WAIT_SOON(atomic_load(&s.further_ready));
    CHECK(atomic_load(&s.further_ready));
    for (int i = 1; i <= TIMES && atomic_load(&test_failures) == 0; i++) {
        WAIT_SOON(code_interrupt(s.further.thread));
        wait_for(&s.further_begun, i);
    }
    CHECK(atomic_load(&s.begun) == 0);
    CHECK(code_interrupt(r.thread));
    finish_program(&r, &s, 1);
}

static long answer_unsupported(void *context, long number, const long args[6])
{
    if (number == CALL_SET) {
        CHECK(code_set_interrupt((void (*)(void))args[0]) == ERROR_NOT_SUPPORTED);
        CHECK(!code_interrupt(thread_self()));
        CHECK(!code_interrupt_waits());
        atomic_store((atomic_bool *)context, true);
    }
    return ORDER_FINISH;
}

static void test_unsupported(Code *code)
{
    atomic_bool asked = false;

    check_finished(run(code, answer_unsupported, &asked), 0);
    CHECK(atomic_load(&asked));
}

void kernel_main(void)
{
    Code *code = load("interrupted");

    if (!SUPPORTED) {
        test_unsupported(code);
        code_unload(code);
        test_end();
    }
    long_one = calculate(LENGTH);
    short_one = calculate(INTERRUPT_LENGTH);
    test_calculation(code);
    test_asked_while_running(code);
    test_longjmp(code);
    test_waiting_call(code);
    test_paused(code);
    test_pause_often(code);
    test_stop(code);
    test_crash(code);
    test_no_room(code);
    test_none(code);
    test_next_run(code);
    test_further_thread(code);
    code_unload(code);
    test_end();
}
