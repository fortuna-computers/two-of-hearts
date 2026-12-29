/* The commands that change what the programs do: "run" and "kill". */
#include <inttypes.h>
#include <limits.h>

#include "internal.h"
#include "platform.h"
#include "process.h"

/* ---- run ---- */

#define RUN_MOST_MS 3600000

static uint64_t run_ms; /* 0: until a key */

static void let_programs_run(void)
{
    static const char line[] = "The programs are running. A key pauses them.";

    kshell_drop_keys();
    kshell_show_line(line);
    uint64_t start = time_now_us();
    processes_resume();
    while (!kshell_key_pressed(line) && (run_ms == 0 || time_now_us() - start < run_ms * 1000))
        kshell_wait(10);
    kshell_work(processes_pause, "pausing", NULL);
    uint64_t ran_ms = (time_now_us() - start) / 1000;

    kshell_show_line("");
    kshell_print(COLOR_NORMAL, "The programs ran for %" PRIu64 ".%03u s.\n", ran_ms / 1000,
                 (unsigned)(ran_ms % 1000));
}

static void run_run(unsigned count, char **words)
{
    run_ms = 0;
    if (count == 1 && (!read_number(words[0], 10, RUN_MOST_MS, &run_ms) || run_ms == 0)) {
        kshell_print(COLOR_ERROR, "%s: not a number of milliseconds, from 1 to %d\n", words[0],
                     RUN_MOST_MS);
        return;
    }
    if (count == 0 && kshell_from_script()) {
        kshell_print(COLOR_ERROR, "run needs a time in a script\n");
        return;
    }
    kshell_then(let_programs_run);
}

/* ---- kill ---- */

#define KILL_WAIT_US 1000000

static void run_kill(unsigned count, char **words)
{
    uint64_t number, start = time_now_us();
    Error e = ERROR_GONE;

    (void)count;
    if (!read_number(words[0], 10, INT_MAX, &number))
        number = 0; /* there is no program 0 */
    else
        e = process_end((int)number);
    if (e == ERROR_NOT_SUPPORTED) {
        kshell_print(COLOR_ERROR, "%s: part of the kernel, so it can't be ended\n", words[0]);
        return;
    }
    if (e != OK && !program_listed((int)number)) {
        kshell_print(COLOR_ERROR, "%s: no program has this number; ps lists them\n", words[0]);
        return;
    }
    /* process_end too: a list with too many programs may not have this one. */
    while (process_end((int)number) == OK || program_listed((int)number)) {
        if (time_now_us() - start >= KILL_WAIT_US) {
            kshell_print(COLOR_NORMAL, "%d is ending\n", (int)number);
            return;
        }
        kshell_wait(10);
    }
    kshell_print(COLOR_NORMAL, "%d ended\n", (int)number);
}

const KshellCommand programs_commands[] = {
    { "run", "[MS]", "lets the programs run, for a time or until a key", false, run_run, NULL },
    { "kill", "NUMBER", "ends a program", false, run_kill, NULL },
    { 0 },
};
