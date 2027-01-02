/* posix.1: what a child inherits though the kernel doesn't hand it over. The umask and the ignored signals go in one
 * variable, such as POSIX_INHERITED=027:SIGHUP,SIGINT, which the child takes out before main. The priority is set after
 * the start. */
#include "signals.h"
#include "start.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../base2h/log.h"

#define VARIABLE "POSIX_INHERITED"
#define USUAL_UMASK 022
#define VALUE_SIZE (8 + _NSIG * SIGNAL_NAME_SIZE)

/* ---- To the child ---- */

static bool is_ours(const char *variable)
{
    return strncmp(variable, VARIABLE "=", sizeof VARIABLE) == 0;
}

/* "027:SIGHUP,SIGINT". */
static void write_value(char value[VALUE_SIZE], mode_t mask, SignalBits ignored)
{
    char name[SIGNAL_NAME_SIZE];
    const char *between = "";

    value += sprintf(value, "%03o:", (unsigned)mask);
    for (int number = 1; number < _NSIG; number++)
        if (ignored & SIGNAL_BIT(number)) {
            signal_name(number, name);
            value += sprintf(value, "%s%s", between, name);
            between = ",";
        }
}

int inherit_variables(const StartPlan *plan, char ***made)
{
    static char *const none[] = { NULL };
    char *const *env = plan->env ? plan->env : none;
    const mode_t mask = current_umask();
    const SignalBits ignored = signals_ignored() & ~SIGNAL_BIT(SIGCHLD) & ~plan->default_signals;
    const bool is_usual = mask == USUAL_UMASK && !ignored;
    size_t count = 0, kept = 0;
    bool has_one = false;

    *made = NULL;
    for (; env[count]; count++)
        has_one |= is_ours(env[count]);
    if (is_usual && !has_one)
        return 0;

    /* The list, and behind it the text of ours. */
    char **list = malloc((count + 2) * sizeof *list + sizeof VARIABLE "=" + VALUE_SIZE);

    if (!list)
        return ENOMEM;
    for (size_t i = 0; i < count; i++)
        if (!is_ours(env[i]))
            list[kept++] = env[i];
    if (!is_usual) {
        char *text = (char *)(list + count + 2);

        write_value(stpcpy(text, VARIABLE "="), mask, ignored);
        list[kept++] = text;
    }
    list[kept] = NULL;
    *made = list;
    return 0;
}

/* On the Nano programs run on one core, and a low one only while no normal one wants to. So this one could wait behind
 * the new program, which never waits itself, and not get to lower it. */
static bool must_rise(const StartPriority *priority)
{
    return priority->own > 0 && priority->childs != 0;
}

static void log_priority(int error, const char *what)
{
    char line[120];

    if (!error)
        return;
    snprintf(line, sizeof line, "the priority of %s couldn't be set: %s", what, strerror(error));
    b2h_log(line);
}

void inherit_priority_begin(StartPriority *priority)
{
    *priority = (StartPriority){ 0 };
    log_priority(read_priority(getpid(), &priority->own), "a new program");
    if (new_program_priority(&priority->childs))
        priority->childs = 0;
    if (must_rise(priority))
        log_priority(write_priority(getpid(), 0), "this program");
}

void inherit_priority_end(const StartPriority *priority, int child)
{
    if (child && priority->childs != 0) {
        const int error = write_priority(child, priority->childs);

        if (error != ESRCH) /* that one has ended already */
            log_priority(error, "a new program");
    }
    if (must_rise(priority))
        log_priority(write_priority(getpid(), priority->own), "this program");
}

/* ---- From the parent ---- */

/* false: it isn't one that we wrote. */
static bool read_value(const char *value, mode_t *mask, SignalBits *ignored)
{
    char *at;
    const unsigned long number = strtoul(value, &at, 8);

    if (*value < '0' || *value > '7' || number > 0777 || *at != ':')
        return false;
    *mask = (mode_t)number;
    *ignored = 0;
    at++;
    while (*at) {
        char name[SIGNAL_NAME_SIZE];
        const size_t length = strcspn(at, ",");

        if (length >= sizeof name)
            return false;
        memcpy(name, at, length);
        name[length] = '\0';

        const int signal = signal_from_name(name);

        if (!signal || signal == SIGKILL || signal == SIGSTOP)
            return false;
        *ignored |= SIGNAL_BIT(signal);
        at += length;
        if (*at == ',' && !*++at)
            return false;
    }
    return true;
}

void inherit_take(void)
{
    const char *value = getenv(VARIABLE);
    mode_t mask;
    SignalBits ignored;

    if (!value)
        return;
    if (read_value(value, &mask, &ignored)) {
        umask(mask);
        for (int number = 1; number < _NSIG; number++)
            if (ignored & SIGNAL_BIT(number) && signal(number, SIG_IGN) == SIG_ERR)
                b2h_log("a signal that the parent ignores couldn't be ignored here");
    } else {
        b2h_log("the variable " VARIABLE " is wrong, so the umask and the signals are the usual ones");
    }
    unsetenv(VARIABLE);
}
