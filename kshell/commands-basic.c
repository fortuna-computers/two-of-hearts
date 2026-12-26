#include "internal.h"
#include "kernel.h"
#include "log.h"

static void run_log(unsigned count, char **words)
{
    (void)count;
    (void)words;
    kshell_print_from(log_read);
    output_show_end();
}

static void run_restart(unsigned count, char **words)
{
    (void)count;
    (void)words;
    kernel_restart();
}

static void run_exit(unsigned count, char **words)
{
    (void)count;
    (void)words;
    kshell_close();
}

const KshellCommand basic_commands[] = {
    { "log", "", "shows the kernel's log", true, run_log, NULL },
    { "restart", "", "restarts the computer", true, run_restart, NULL },
    { "exit", "", "leaves kshell, and the programs go on", false, run_exit, NULL },
    { 0 },
};
