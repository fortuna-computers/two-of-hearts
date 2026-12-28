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
    static ThreadInfo threads[KSHELL_THREADS];
    size_t count = threads_list(threads, KSHELL_THREADS);
    bool found = false;

    for (size_t i = 0; i < count && i < KSHELL_THREADS; i++) {
        const ThreadInfo *t = &threads[i];

        if (t->stack_used * 100 <= t->stack * MOST_STACK) /* also if unknown: both are 0 */
            continue;
        found = true;
        kshell_print(COLOR_ERROR, "thread %s: %zu%% of its stack used, %zu of %zu bytes\n",
                     t->name, t->stack_used * 100 / t->stack, t->stack_used, t->stack);
    }
    if (count > KSHELL_THREADS) {
        found = true;
        kshell_print(COLOR_ERROR, "threads: the stacks of %zu weren't checked, only of %d\n",
                     count - KSHELL_THREADS, KSHELL_THREADS);
    }
    return found;
}

static Check *const checks[] = { check_parts, check_memory, check_stacks };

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
