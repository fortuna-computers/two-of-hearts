#include "first-program.h"

#include <stdio.h>

#include "kernel.h"
#include "log.h"
#include "module.h"
#include "part.h"
#include "platform_limits.h"
#include "process.h"
#include "process/signals.h"

#define PATH "/rom/bin/init"
#define ANSWER_US 6000000 /* to answer "stop"; init asks its own children first */
#define FORCED_US 2000000 /* to end by force */
#define REASON_SIZE 128

static Lock action_lock; /* held during a whole start or stop, so that they come one after the other */
static Lock state_lock;  /* covers all below, and is never held while something waits */
static bool running;
static int number;         /* 0: none */
static bool ended;         /* the last one started has ended, perhaps before its start returned */
static bool stop_asked;    /* by the action, so its end is no surprise */
static bool start_refused; /* at the start of the computer nothing starts it */
static Thread *waiter;     /* for the end, or NULL */

/* ---- Its end ---- */

static void describe_end(const ProcessEnd *end, char *text, size_t size)
{
    switch (end->reason) {
    case PROCESS_FINISHED:
        snprintf(text, size, "ended with result %d", end->result);
        break;
    case PROCESS_CRASHED:
        snprintf(text, size, "crashed: log says why");
        break;
    case PROCESS_STOPPED:
        snprintf(text, size, "was stopped");
        break;
    }
}

/* In init's last thread. */
static void init_ended(int its_number, const ProcessEnd *end, void *arg)
{
    char how[REASON_SIZE - sizeof "init "], reason[REASON_SIZE];

    (void)its_number;
    (void)arg;
    lock(&state_lock);
    bool expected = stop_asked;
    ended = true;
    running = false;
    number = 0;
    if (waiter)
        thread_wake(waiter);
    unlock(&state_lock);

    describe_end(end, how, sizeof how);
    log_info("init", "%s", how);
    if (expected || processes_are_ending())
        return;
    snprintf(reason, sizeof reason, "init %s", how);
    kshell_ask_because(reason);
}

/* False if the time ran out. */
static bool wait_end(uint64_t limit_us)
{
    uint64_t start = time_now_us(), passed;
    bool over;

    for (;;) {
        lock(&state_lock);
        over = ended;
        waiter = over ? NULL : thread_self();
        unlock(&state_lock);
        passed = time_now_us() - start;
        if (over || passed >= limit_us)
            break;
        thread_sleep((uint32_t)((limit_us - passed + 999) / 1000));
    }
    lock(&state_lock);
    waiter = NULL;
    unlock(&state_lock);
    return over;
}

/* ---- Starting and stopping it. With action_lock ---- */

static bool is_running(void)
{
    lock(&state_lock);
    bool is = running;
    unlock(&state_lock);
    return is;
}

static Error start_init(void)
{
    const char *args[] = { "init", NULL };
    const ProcessDescription description = { .path = PATH, .args = args };
    int started;

    lock(&state_lock);
    ended = stop_asked = false;
    unlock(&state_lock);
    Error e = process_start_from_kernel(&description, init_ended, NULL, &started);
    if (e == OK) {
        lock(&state_lock);
        if (!ended) {
            running = true;
            number = started;
        }
        unlock(&state_lock);
    } else if (e == ERROR_FILE_NOT_FOUND || e == ERROR_GONE) {
        log_info("init", "none in this image");
    } else {
        log_error("init", "can't start: %s", error_text(e));
    }
    return e;
}

static Error stop_init(char *answer, size_t size)
{
    lock(&state_lock);
    int its_number = number;
    start_refused = true; /* the computer may not have come to it yet */
    stop_asked = true;
    unlock(&state_lock);
    if (!its_number)
        return OK;
    process_tell(its_number, "stop"); /* if it is lost, the log says so, and init ends by force */
    if (wait_end(ANSWER_US))
        return OK;
    process_end(its_number);
    snprintf(answer, size, "it didn't answer \"stop\", and was ended by force");
    return wait_end(FORCED_US) ? OK : ERROR_TIME_LIMIT;
}

/* ---- At the start of the computer ---- */

static void ask_kshell(Error e)
{
    char reason[REASON_SIZE];

    if (e == OK || e == ERROR_FILE_NOT_FOUND || e == ERROR_GONE || processes_are_ending())
        return;
    snprintf(reason, sizeof reason, "init can't start: %s", error_text(e));
    kshell_ask_because(reason);
}

static void run_first_start(void *arg)
{
    (void)arg;
    lock(&action_lock);
    lock(&state_lock);
    bool wanted = !start_refused && !running;
    unlock(&state_lock);
    Error e = wanted ? start_init() : OK;
    unlock(&action_lock);
    ask_kshell(e);
}

void first_program_leave_out(void)
{
    start_refused = true; /* there are no other threads yet */
}

void first_program_start(void)
{
    if (thread_create("init", run_first_start, NULL, FIRST_PROGRAM_STACK_SIZE, PRIORITY_NORMAL))
        return;
    log_error("init", "can't start: %s", error_text(ERROR_NO_MEMORY));
    ask_kshell(ERROR_NO_MEMORY);
}

/* ---- The part ---- */

static Error run_start(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    (void)answer;
    (void)size;
    lock(&action_lock);
    Error e = is_running() ? OK : start_init();
    unlock(&action_lock);
    return e;
}

static Error run_stop(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    lock(&action_lock);
    Error e = stop_init(answer, size);
    unlock(&action_lock);
    return e;
}

static const Value values[] = {
    { "running", VALUE_BOOL, &running, .help = "the first program, " PATH },
    { "number", VALUE_INT, &number, .help = "its number in /proc; 0: it isn't running" },
    { 0 },
};

static const Action actions[] = {
    { "start", NULL, "starts it, if it isn't running", run_start, false },
    { "stop", NULL, "asks it to stop, and after 6 s ends it by force", run_stop, false },
    { 0 },
};

static Part part = { .name = "init", .lock = &state_lock, .values = values, .actions = actions };

static void first_program_init(void)
{
    lock_init(&action_lock);
    lock_init(&state_lock);
    part_register(&part);
}

MODULE(first_program_init);
