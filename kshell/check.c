/* The command "check": all that looks wrong, one line each. It also runs when kshell opens. */
#include "internal.h"
#include "part.h"
#include "platform.h"

/* Each prints what it finds, and returns whether there was anything. */
typedef bool Check(void);

static bool check_parts(void)
{
    static char text[2048];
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

#define LEAST_FREE (1024 * 1024)

static bool check_memory(void)
{
    MemInfo info;

    mem_info(&info);
    if (info.total == 0 || info.free >= LEAST_FREE) /* 0: unknown */
        return false;
    kshell_print(COLOR_ERROR, "memory: %zu KB free, normally at least %d\n", info.free / 1024,
                 LEAST_FREE / 1024);
    return true;
}

#define MOST_THREADS 64
#define MOST_STACK 90 /* percent */

static bool check_stacks(void)
{
    static ThreadInfo threads[MOST_THREADS];
    size_t count = threads_list(threads, MOST_THREADS);
    bool found = false;

    for (size_t i = 0; i < count && i < MOST_THREADS; i++) {
        const ThreadInfo *t = &threads[i];

        if (t->stack_used * 100 <= t->stack * MOST_STACK) /* also if unknown: both are 0 */
            continue;
        found = true;
        kshell_print(COLOR_ERROR, "thread %s: %zu%% of its stack used, %zu of %zu bytes\n",
                     t->name, t->stack_used * 100 / t->stack, t->stack_used, t->stack);
    }
    if (count > MOST_THREADS) {
        found = true;
        kshell_print(COLOR_ERROR, "threads: the stacks of %zu weren't checked, only of %d\n",
                     count - MOST_THREADS, MOST_THREADS);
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
