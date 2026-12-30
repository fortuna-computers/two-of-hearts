/* The command "check": all that looks wrong, one line each. It also runs when kshell opens. */
#include "internal.h"
#include "part.h"
#include "platform.h"
#include "platform_limits.h"

/* Each prints what it finds, and returns whether there was anything. */
typedef bool Check(void);

static bool check_parts(void)
{
    static char text[KSHELL_PROBLEMS_SIZE];
    bool found = false;

    for (Part *part = part_next(NULL); part; part = part_next(part)) {
        size_t length = part_problems(part, text, sizeof text);

        if (length == 0)
            continue;
        found = true;
        kshell_print(COLOR_ERROR, "%s", text);
        if (length >= sizeof text)
            kshell_print(COLOR_ERROR, "\n%s: and more; show %s has it all\n", part->name,
                         part->name);
    }
    return found;
}

static bool check_memory(void)
{
    MemInfo info;

    mem_info(&info);
    if (info.total == 0 || info.free >= MEMORY_WARNING) /* 0: unknown */
        return false;
    kshell_print(COLOR_ERROR, "memory: %zu KB free, normally at least %d\n", info.free / 1024,
                 MEMORY_WARNING / 1024);
    return true;
}

#define MOST_STACK 90 /* percent */

static bool check_stacks(void)
{
    size_t count, more;
    const ThreadInfo *threads = kshell_list_threads(&count, &more);
    bool found = false;

    for (size_t i = 0; i < count; i++) {
        const ThreadInfo *t = &threads[i];

        if (t->stack_used * 100 <= t->stack * MOST_STACK) /* also if unknown: both are 0 */
            continue;
        found = true;
        kshell_print(COLOR_ERROR, "thread %s: %zu%% of its stack used, %zu of %zu bytes\n",
                     t->name, t->stack_used * 100 / t->stack, t->stack_used, t->stack);
    }
    if (more > 0) {
        found = true;
        kshell_print(COLOR_ERROR, "threads: the stacks of %zu weren't checked, only of %d\n",
                     more, KSHELL_THREADS);
    }
    return found;
}

uint64_t kshell_lock_wait_limit_us = 10000000;

static bool check_program_locks(int number)
{
    size_t count, more;
    const ProcessThreadInfo *threads = kshell_list_program_threads(number, &count, &more);
    bool found = false;

    for (size_t i = 0; i < count; i++) {
        ProcessThreadDetails details;

        /* A thread that ended meanwhile, or a damaged one after a crash, is passed over. */
        if (process_thread_details(number, threads[i].number, &details) != LOOK_OK ||
            details.wait != THREAD_WAITS_LOCK)
            continue;
        uint64_t now = time_now_us();
        if (now < details.since_us + kshell_lock_wait_limit_us)
            continue;
        found = true;
        kshell_print(COLOR_ERROR, "program %d, thread %d: ", number, threads[i].number);
        kshell_print_wait(COLOR_ERROR, number, &details);
        kshell_print(COLOR_ERROR, "\n");
    }
    if (more > 0) {
        found = true;
        kshell_print(COLOR_ERROR, "program %d: the locks of %zu threads weren't checked, only of %d\n",
                     number, more, KSHELL_THREADS);
    }
    return found;
}

static bool check_locks(void)
{
    size_t programs = processes_list(NULL, 0);
    bool found = false;

    for (int number = 0; (number = kshell_program_after(number)) != 0;)
        found |= check_program_locks(number);
    if (programs > KSHELL_PROGRAMS) {
        found = true;
        kshell_print(COLOR_ERROR, "programs: the locks of %zu older ones weren't checked\n",
                     programs - KSHELL_PROGRAMS);
    }
    return found;
}

static Check *const checks[] = { check_parts, check_memory, check_stacks, check_locks };

static void run_check(unsigned count, char **words)
{
    bool found = false;

    (void)count;
    (void)words;
    for (size_t i = 0; i < sizeof checks / sizeof checks[0]; i++)
        found |= checks[i]();
    if (!found)
        kshell_print(COLOR_NORMAL, "Nothing looks wrong.\n");
}

const KshellCommand check_commands[] = {
    { "check", "", "shows only what looks wrong", true, run_check, NULL },
    { 0 },
};
