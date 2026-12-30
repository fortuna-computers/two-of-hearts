/* A program whose function interrupts it (code_interrupt) and then does what it shouldn't: it reaches the
 * kernel, which reads the program's stack to go back, but only the program goes wrong. Also how long an
 * interruption takes. What it does when all is right: test/platform/interrupt.c. */
#include "esp_timer.h"
#include "kernel.h"
#include "log.h"
#include "nano.h"
#include "programs/interrupt-wrong.h"
#include "programs/interrupted.h"
#include "running.h"

#define TIMES 200
#define MANY 100000
#define PERIOD_US 47 /* of the interruptions of a calculation, which takes much longer */

typedef struct {
    long what;
    uintptr_t address;
    Thread *owner;
    atomic_bool set, enough;
    atomic_int turns, begun;
    _Atomic uint64_t begun_us;
} Wrong;

static long answer(void *context, long number, const long args[6])
{
    Wrong *w = context;

    switch (number) {
    case WRONG_WHAT:
        return w->what;
    case WRONG_WHERE:
        return (long)w->address;
    case WRONG_SET:
        CHECK(code_set_interrupt((void (*)(void))args[0]) == OK);
        atomic_store(&w->set, true);
        return 0;
    case WRONG_TURN:
        atomic_fetch_add(&w->turns, 1);
        return atomic_load(&w->enough);
    case WRONG_BEGUN:
        atomic_store(&w->begun_us, time_now_us());
        atomic_fetch_add(&w->begun, 1);
        thread_wake(w->owner);
        return 0;
    default:
        CHECK(false);
        return 0;
    }
}

static void start(Running *r, Code *code, Wrong *w)
{
    w->owner = thread_self();
    start_running(r, code, answer, w);
    WAIT_SOON(atomic_load(&w->set) || atomic_load(&r->over));
}

/* It goes on after the interruption, and ends by itself. */
static void check_goes_on(Code *code, long what, uintptr_t address, int times)
{
    Wrong w = { .what = what, .address = address };
    Running r;

    start(&r, code, &w);
    for (int i = 1; i <= times; i++) {
        WAIT_SOON(code_interrupt(r.thread));
        WAIT_SOON(atomic_load(&w.begun) >= i);
        CHECK(atomic_load(&w.begun) == i);
        int turns = atomic_load(&w.turns);
        WAIT_SOON(atomic_load(&w.turns) >= turns + 2);
    }
    atomic_store(&w.enough, true);
    check_finished(finish(&r), WRONG_RESULT);
}

/* where: how the text begins. */
static void check_refused(const char *name, Code *code, long what, uintptr_t address, const char *where)
{
    Wrong w = { .what = what, .address = address };
    Running r;

    start(&r, code, &w);
    if (what != WRONG_ALONE)
        CHECK(code_interrupt(r.thread));
    CodeEnd end = finish(&r);
    bool right = end.reason == CODE_CRASHED && strcmp(end.what, "invalid instruction") == 0 &&
                 strncmp(end.where, where, strlen(where)) == 0;
    CHECK(right);
    if (!right)
        log_info("test", "%s: ended with %d, %d: %s | %s", name, (int)end.reason, end.result, end.what,
                 end.where);
    check_goes_on(code, WRONG_NOTHING, 0, 1);
}

/* What it does then depends on what was in its stack. */
static void check_only_it_is_wrong(Code *code, long what)
{
    Wrong w = { .what = what };
    Running r;

    start(&r, code, &w);
    CHECK(code_interrupt(r.thread));
    for (int i = 0; i < 100 && !atomic_load(&r.over); i++)
        thread_sleep(1);
    code_stop(r.thread); /* r isn't released yet, so its thread is there even if the program is over */
    CodeEnd end = finish(&r);
    CHECK(end.reason != CODE_FINISHED);
    check_goes_on(code, WRONG_NOTHING, 0, 1);
}

static void test_wrong_sp(Code *code)
{
    static uint32_t victim[256];

    for (size_t i = 0; i < 256; i++)
        victim[i] = 0xa5a5a5a5;
    check_refused("alone", code, WRONG_ALONE, 0, "position 0x");
    check_refused("sp 0", code, WRONG_SP, 0, "position 0x");
    check_refused("sp at the end of the addresses", code, WRONG_SP, (uintptr_t)-16, "position 0x");
    check_refused("sp not aligned", code, WRONG_SP, 0x48000004, "position 0x");
    check_refused("sp in the kernel's variables", code, WRONG_SP, (uintptr_t)victim & ~15u, "position 0x");
    check_refused("sp in the program's variables", code, WRONG_SP, code->variables, "position 0x");
    for (size_t i = 0; i < 256; i++)
        CHECK(victim[i] == 0xa5a5a5a5);
}

static void test_wrong_frame(Code *code)
{
    check_only_it_is_wrong(code, WRONG_MOVED_SP);
    check_only_it_is_wrong(code, WRONG_RUBBISH);
    /* In code of the kernel that runs all the time. */
    check_goes_on(code, WRONG_LOOPS, (uintptr_t)thread_self, 20);
    check_goes_on(code, WRONG_LOOPS, (uintptr_t)thread_sleep & ~3u, 20);
}

static void test_given_inside(Code *code)
{
    check_goes_on(code, WRONG_GIVES_AGAIN, 0, 20);
    check_goes_on(code, WRONG_TAKES_BACK, 0, 1);
}

static void test_time(Code *code)
{
    Wrong w = { .what = WRONG_NOTHING };
    Running r;
    uint64_t sum = 0, most = 0;

    start(&r, code, &w);
    for (int i = 1; i <= TIMES; i++) {
        uint64_t start_us = time_now_us();
        while (!code_interrupt(r.thread)) {
            thread_sleep(1);
            start_us = time_now_us();
        }
        while (atomic_load(&w.begun) < i && time_now_us() - start_us < SOON_US)
            thread_sleep(100);
        if (atomic_load(&w.begun) < i)
            break;
        uint64_t took = atomic_load(&w.begun_us) - start_us;
        sum += took;
        most = took > most ? took : most;
        thread_sleep(1); /* so that the function is over */
    }
    CHECK(atomic_load(&w.begun) == TIMES);
    atomic_store(&w.enough, true);
    check_finished(finish(&r), WRONG_RESULT);
    log_info("test", "from code_interrupt to a call of the function: %u ns, at most %u us",
             (unsigned)(sum * 1000 / TIMES), (unsigned)most);
}

/* ---- Many, anywhere in a calculation ---- */

typedef struct {
    Calculated long_one, short_one; /* what the calculations must give */
    atomic_bool set, enough;
    atomic_int calculated, begun, wrong;
    Thread *thread;
    esp_timer_handle_t timer;
    int asked;
} Often;

static bool is_wrong(Calculated right, long sum, long fraction)
{
    return (unsigned)sum != right.sum || fraction != fraction_of(right);
}

static long answer_often(void *context, long number, const long args[6])
{
    Often *o = context;

    switch (number) {
    case CALL_SET:
        CHECK(code_set_interrupt((void (*)(void))args[0]) == OK);
        atomic_store(&o->set, true);
        return 0;
    case CALL_CALCULATED:
        atomic_fetch_add(&o->wrong, is_wrong(o->long_one, args[0], args[1]));
        atomic_fetch_add(&o->calculated, 1);
        return !atomic_load(&o->enough) ? ORDER_CALCULATE : ORDER_FINISH;
    case CALL_BEGUN:
        atomic_fetch_add(&o->wrong, args[0] != 1 || is_wrong(o->short_one, args[1], args[2]));
        atomic_fetch_add(&o->begun, 1);
        return INTERRUPT_RETURN;
    case CALL_ENDING:
        return 0;
    default:
        atomic_fetch_add(&o->wrong, 1);
        return ORDER_FINISH;
    }
}

/* In the thread of IDF's timers, which has a higher priority. */
static void ask(void *arg)
{
    Often *o = arg;

    code_interrupt(o->thread);
    if (++o->asked == MANY)
        CHECK(esp_timer_stop(o->timer) == ESP_OK);
}

static void test_often(void)
{
    Code *code = load("interrupted");
    Often o = { .long_one = calculate(LENGTH), .short_one = calculate(INTERRUPT_LENGTH) };
    Running r;

    start_running(&r, code, answer_often, &o);
    WAIT_SOON(atomic_load(&o.set));
    o.thread = r.thread;
    CHECK(esp_timer_create(&(esp_timer_create_args_t){ .callback = ask, .arg = &o, .name = "often" },
                           &o.timer) == ESP_OK);
    uint64_t start_us = time_now_us();
    CHECK(esp_timer_start_periodic(o.timer, PERIOD_US) == ESP_OK);
    WAIT_SOON(!esp_timer_is_active(o.timer));
    uint64_t took_us = time_now_us() - start_us;
    CHECK(esp_timer_delete(o.timer) == ESP_OK);

    atomic_store(&o.enough, true);
    CodeEnd end = finish(&r);
    CHECK(end.reason == CODE_FINISHED && end.result == atomic_load(&o.begun));
    /* Two in a row, when the timer was late, may be one. */
    CHECK(atomic_load(&o.begun) > MANY * 99 / 100 && atomic_load(&o.begun) <= MANY);
    CHECK(atomic_load(&o.wrong) == 0);
    log_info("test", "%d interruptions of %d calculations in %u ms, %d wrong", atomic_load(&o.begun),
             atomic_load(&o.calculated), (unsigned)(took_us / 1000), atomic_load(&o.wrong));
    code_unload(code);
}

void kernel_main(void)
{
    if (!PROTECT_PROGRAMS) {
        test_print("this kernel has no memory protection\n");
        test_end();
    }

    Code *code = load("interrupt-wrong");

    test_wrong_sp(code);
    test_wrong_frame(code);
    test_given_inside(code);
    test_time(code);
    code_unload(code);
    test_often();
    test_end();
}
