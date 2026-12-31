/* Commands that go on with keys: kshell_then, kshell_confirm and the progress of kshell_work. The
 * commands are actions of the computer's part "test", which run inside the command "do". */
#include <stdatomic.h>

#include "driver.h"
#include "internal.h"
#include "kernel.h"
#include "kshell.h"
#include "log.h"
#include "part.h"
#include "pc.h"
#include "process.h"
#include "script-user.h"

/* ---- The computer ---- */

static void print_answer(void)
{
    bool yes = kshell_confirm("Really?");

    kshell_print(COLOR_NORMAL, "answer: %s\n", yes ? "yes" : "no");
}

/* A second part after the first. */
static void ask_twice(void)
{
    print_answer();
    kshell_then(print_answer);
}

static void restart_screen(void *arg)
{
    (void)arg;
    thread_sleep(300);
    CHECK(driver_restart(&graphics_driver.common) == OK);
    for (;;)
        thread_sleep(FOREVER);
}

static void restart_screen_soon(void)
{
    CHECK(thread_create("restart", restart_screen, NULL, 8192, PRIORITY_NORMAL));
}

static void print_lines(void)
{
    for (int i = 0; i < 100; i++)
        kshell_print(COLOR_NORMAL, "line %d of the part\n", i);
}

static atomic_int steps;
static atomic_bool cancelled;

static void show_steps(char *line, size_t size)
{
    /* Longer than the screen, which has 137 columns. */
    snprintf(line, size, "step %d of the work%150s", atomic_load(&steps), "the end of the line");
}

static void cancel_steps(void)
{
    atomic_store(&cancelled, true);
}

static const KshellProgress progress = { show_steps, cancel_steps, .esc_cancels = false };

/* A step each half a second, until this one; then nothing more, until it is cancelled or ends. */
static int last_step, most_ms;

static void make_steps(void)
{
    uint64_t start = time_now_us();

    while (!atomic_load(&cancelled) && time_now_us() - start < (uint64_t)most_ms * 1000) {
        thread_sleep(50);
        int step = (int)((time_now_us() - start) / 500000);
        if (step <= last_step)
            atomic_store(&steps, step);
    }
}

static void work_with_steps(void)
{
    atomic_store(&steps, 0);
    atomic_store(&cancelled, false);
    kshell_work(make_steps, "stepping", &progress);
    kshell_print(COLOR_NORMAL, "%s\n", atomic_load(&cancelled) ? "cancelled" : "all done");
}

static Error run_confirm(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    snprintf(answer, size, "the first part");
    kshell_then(ask_twice);
    return OK;
}

static Error run_new_screen(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    (void)answer;
    (void)size;
    restart_screen_soon();
    kshell_then(print_answer);
    return OK;
}

static Error run_long(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    (void)answer;
    (void)size;
    kshell_then(print_lines);
    return OK;
}

static Error begin_steps(int last, int ms)
{
    last_step = last;
    most_ms = ms;
    kshell_then(work_with_steps);
    return OK;
}

static Error run_moving(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    (void)answer;
    (void)size;
    return begin_steps(1000, 7000);
}

static Error run_stopping(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    (void)answer;
    (void)size;
    return begin_steps(1, 60000);
}

static Error run_moving_screen(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    (void)answer;
    (void)size;
    restart_screen_soon();
    return begin_steps(0, 60000);
}

static const Action actions[] = {
    { "confirm", .run = run_confirm },
    { "new-screen", .run = run_new_screen },
    { "long", .run = run_long },
    { "moving", .run = run_moving },
    { "stopping", .run = run_stopping },
    { "moving-screen", .run = run_moving_screen },
    { 0 },
};
static Part part = { .name = "test", .actions = actions };

static void run_computer(void)
{
    processes_init();
    part_register(&part);
    drivers_start(platform_drivers);
    kshell_init();
    log_info("test", "the computer is ready");
}

/* ---- The user ---- */

static void prompt(void)
{
    EXPECT("kshell> ");
}

/* Is it nowhere in what came after from, up to what the last EXPECT found? */
static bool absent(size_t from, const char *unwanted)
{
    const char *found = strstr(text + from, unwanted);

    return !found || found >= text + seen;
}

static void answer_with(const char *keys, const char *first, const char *second)
{
    type("do test confirm\ry"); /* the y comes too soon: it isn't an answer */
    EXPECT("the first part\n");
    EXPECT("Really?");
    thread_sleep(100);
    type(keys);
    EXPECT(first);
    EXPECT("Really?");
    thread_sleep(100);
    type("y");
    EXPECT(second);
    prompt();
}

static void test_confirm(void)
{
    answer_with("y", "answer: yes\n", "answer: yes\n");
    answer_with("n", "answer: no\n", "answer: yes\n");
    answer_with("Y", "answer: no\n", "answer: yes\n");
    answer_with("\033", "answer: no\n", "answer: yes\n");
    answer_with("\r", "answer: no\n", "answer: yes\n");
    answer_with("\001yyy\r", "answer: no\n", "answer: yes\n"); /* a script's line */

    CHECK(strcmp(ASK("do test confirm"), "the first part\nanswer: no\nanswer: no\n") == 0);
}

static void test_new_screen(void)
{
    type("do test new-screen\r");
    EXPECT("Really?");
    EXPECT(" since the start\n");
    EXPECT("Really?");
    type("y");
    EXPECT("answer: yes\n");
    prompt();

    type("do test moving-screen\r");
    EXPECT("step 0 of the work");
    EXPECT(" since the start\n");
    EXPECT("step 0 of the work");
    type("\x03");
    EXPECT("cancelled\n");
    prompt();
}

static void test_long_output(void)
{
    type("do test long\r");
    EXPECT("q quit");
    type("q");
    prompt();
    CHECK(strstr(ASK("do test long"), "line 99 of the part\n") != NULL);
}

static void test_progress(void)
{
    size_t before = seen;

    type("do test moving\r");
    EXPECT("step 0 of the work");
    EXPECT("step 5 of the work");
    EXPECT("step 13 of the work");
    EXPECT("all done\n");
    prompt();
    CHECK(absent(before, "taking long"));
    CHECK(absent(before, "the end of the line")); /* it was cut */

    before = seen;
    CHECK(strcmp(ASK("do test moving"), "ok\nall done\n") == 0);
    CHECK(strstr(text + before, "taking long") == NULL && strstr(text + before, "step") == NULL);
}

static void test_stuck_progress(void)
{
    type("do test stopping\r");
    EXPECT("step 1 of the work");
    uint64_t start = time_now_us();
    EXPECT("stepping is taking long");
    CHECK(time_now_us() - start >= 4000000);
    type("w");
    EXPECT("step 1 of the work"); /* it comes back */
    EXPECT("stepping is taking long");
    type("\001check\r"); /* its c isn't an answer */
    thread_sleep(100);
    type("\x03");
    EXPECT("cancelled\n");
    prompt();
}

void kernel_main(void)
{
    if (getenv("TEST_CASE")) {
        run_computer();
        return;
    }
    start_with_link();
    test_confirm();
    test_new_screen();
    test_long_output();
    test_progress();
    test_stuck_progress();
    end_with_link();
    test_end();
}
