/* What a program inherits from the one that starts it, in posix.1: the umask, the ignored signals and the priority.
 * Compared with Linux (posix-compare.h). Without arguments: all that is compared. With a letter: what only we have. */
#ifndef ON_LINUX
#include "posix-inherit-linux.h"
#define ITSELF "/tmp/posix-inherit.prog"
#endif
#include "posix-compare.h"
#include "posix-children.h"

#include <sys/resource.h>
#include <time.h>

#define USUAL_MASK 022

/* ---- The children ---- */

static bool is_ignored(int signal)
{
    struct sigaction now;

    MUST(sigaction(signal, NULL, &now) == 0);
    return now.sa_handler == SIG_IGN;
}

static bool has_trace(char **env)
{
    for (; *env; env++)
        if (strstr(*env, "INHERITED"))
            return true;
    return false;
}

/* The mask, and 64 more for each of the two signals that is ignored. */
static int tell(char **env)
{
    if (has_trace(env) || has_trace(environ))
        return 255;
    return (int)umask(0) + (is_ignored(SIGHUP) ? 64 : 0) + (is_ignored(SIGTERM) ? 128 : 0);
}

/* Says that it is there, and ends when something comes. */
static int wait_for_byte(void)
{
    char byte = 'x';

    MUST(write(1, &byte, 1) == 1 && read(0, &byte, 1) == 1);
    return 5;
}

static int child(char **args, char **env)
{
    if (strcmp(args[1], "tell") == 0)
        return tell(env);
    if (strcmp(args[1], "wait") == 0)
        return wait_for_byte();
    if (strcmp(args[1], "priority") == 0)
        return getpriority(PRIO_PROCESS, 0) + 20;
    if (strcmp(args[1], "busy") == 0) { /* calculates until it has this priority, which the one that started it sets */
        while (getpriority(PRIO_PROCESS, 0) + 20 != atoi(args[2]))
            for (volatile int i = 0; i < 500000; i++)
                ;
        return 5;
    }
    if (strcmp(args[1], "keeps") == 0) {
        setpriority(PRIO_PROCESS, 0, 5);
        execl(args[0], args[0], "priority", NULL);
    }
    if (strcmp(args[1], "turn") == 0) /* into the same program, with the next word */
        execv(args[0], (char *[]){ args[0], args[2], NULL });
    return 200;
}

/* ---- Ways to start one ---- */

static const char *spawn_with(const posix_spawnattr_t *attributes, char *const *args, char *const *env)
{
    pid_t started;

    MUST(posix_spawn(&started, CHILD, NULL, attributes, args, env) == 0);
    return end_of(started);
}

static char *const tell_args[] = { CHILD, "tell", NULL };
static char *const turn_args[] = { CHILD, "turn", "tell", NULL };

static void all_ways(const char *what)
{
    SAY("%s, posix_spawn: %s", what, spawn_with(NULL, tell_args, environ));
    SAY("%s, with other variables: %s", what, spawn_with(NULL, tell_args, (char *[]){ "WORD=x", NULL }));
    SAY("%s, without variables: %s", what, spawn_with(NULL, tell_args, (char *[]){ NULL }));
    SAY("%s, and exec: %s", what, spawn_with(NULL, turn_args, environ));
    SAY("%s, system: %s", what, status_text(system(CHILD " tell")));

    const pid_t started = vfork();

    if (started == 0) {
        execv(CHILD, tell_args);
        _exit(99);
    }
    SAY("%s, vfork: %s", what, end_of(started));
}

/* What the lines of vfork's child change is for the new program, and not for this one. */
static void child_lines(void)
{
    pid_t started = vfork();

    if (started == 0) {
        umask(077);
        signal(SIGHUP, SIG_IGN);
        signal(SIGTERM, SIG_DFL);
        execv(CHILD, tell_args);
        _exit(99);
    }
    SAY("the child's lines: %s", end_of(started));
    SAY("here: %d %d", is_ignored(SIGHUP), is_ignored(SIGTERM));
    CALL(umask(027));
    started = vfork();
    if (started == 0) {
        umask(0);
        _exit(3);
    }
    SAY("without exec: %s", end_of(started));
    CALL(umask(027));
}

static void defaults(void)
{
    posix_spawnattr_t a;
    sigset_t set;

    MUST(signal(SIGHUP, SIG_IGN) != SIG_ERR && posix_spawnattr_init(&a) == 0);
    MUST(sigemptyset(&set) == 0 && sigaddset(&set, SIGHUP) == 0 && posix_spawnattr_setsigdefault(&a, &set) == 0);
    SAY("the flag isn't set: %s", spawn_with(&a, tell_args, environ));
    MUST(posix_spawnattr_setflags(&a, POSIX_SPAWN_SETSIGDEF) == 0);
    SAY("SETSIGDEF: %s", spawn_with(&a, tell_args, environ));
    SAY("here: %d", is_ignored(SIGHUP));
    MUST(posix_spawnattr_destroy(&a) == 0);
}

static void after_sigterm(const char *what)
{
    posix_spawn_file_actions_t actions;
    int to[2], from[2];
    char byte;
    pid_t started;

    MUST(pipe2(to, O_CLOEXEC) == 0 && pipe2(from, O_CLOEXEC) == 0 && posix_spawn_file_actions_init(&actions) == 0);
    MUST(posix_spawn_file_actions_adddup2(&actions, to[0], 0) == 0);
    MUST(posix_spawn_file_actions_adddup2(&actions, from[1], 1) == 0);
    MUST(posix_spawn(&started, CHILD, &actions, NULL, (char *[]){ CHILD, "wait", NULL }, environ) == 0);
    MUST(posix_spawn_file_actions_destroy(&actions) == 0 && read(from[0], &byte, 1) == 1);
    MUST(kill(started, SIGTERM) == 0);
    usleep(50000); /* or the byte could come before the signal */
    MUST(write(to[1], &byte, 1) == 1); /* to[0] is open here, so nobody gets SIGPIPE */
    SAY("SIGTERM %s: %s", what, end_of(started));
    MUST(close(to[0]) == 0 && close(to[1]) == 0 && close(from[0]) == 0 && close(from[1]) == 0);
}

static int compare(void)
{
    compare_begin();
    children_begin();
    signal(SIGHUP, SIG_DFL); /* what the tests of the PC give to Linux's program may be another */
    signal(SIGTERM, SIG_DFL);
    umask(USUAL_MASK);
    SAY("nothing: %s", spawn_with(NULL, tell_args, environ));
    after_sigterm("as usual");
    umask(027);
    SAY("the mask: %s", spawn_with(NULL, tell_args, environ));
    MUST(signal(SIGTERM, SIG_IGN) != SIG_ERR);
    all_ways("both");
    after_sigterm("ignored");
    child_lines();
    defaults();
    umask(USUAL_MASK);
    children_end();
    return compare_end();
}

/* ---- Only for us ---- */

#ifndef ON_LINUX

static int started_by_base2h(const char *word)
{
    const char *args[] = { "child", word, NULL };
    B2hEnd end;
    int started;

    MUST(b2h_process_start(ITSELF, args, NULL, NULL, NULL, &started) == OK);
    MUST(b2h_process_wait(started, &end, 20000) == OK && end.how == B2H_FINISHED);
    return end.result;
}

static int spawned(char *word, char *more)
{
    pid_t started;
    int status;

    MUST(posix_spawn(&started, ITSELF, NULL, NULL, (char *[]){ ITSELF, word, more, NULL }, environ) == 0);
    MUST(waitpid(started, &status, 0) == started && WIFEXITED(status));
    return WEXITSTATUS(status);
}

/* Programs of ours in between give the variable on as any other. */
static void variable(void)
{
    static const char *const wrong[] = { "", "27", "9:", "1027:", "027:SIGTERM,", "027:SIGNOT", "027:SIGKILL", "-27:" };

    umask(077);
    MUST(started_by_base2h("tell") == USUAL_MASK); /* they don't make it */
    umask(USUAL_MASK);
    MUST(setenv("POSIX_INHERITED", "077:SIGTERM", 1) == 0 && started_by_base2h("tell") == 077 + 128);
    MUST(spawned("tell", NULL) == USUAL_MASK); /* and this one doesn't give on what isn't its own */
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++)
        MUST(setenv("POSIX_INHERITED", wrong[i], 1) == 0 && started_by_base2h("tell") == USUAL_MASK);
    MUST(unsetenv("POSIX_INHERITED") == 0);
    MUST(signal(SIGCHLD, SIG_IGN) != SIG_ERR && spawned("tell", NULL) == USUAL_MASK);
    signal(SIGCHLD, SIG_DFL);
}

static void priorities(void)
{
    pid_t started;

    MUST(spawned("priority", NULL) == 20 && setpriority(PRIO_PROCESS, 0, 5) == 0);
    /* A child may be faster than what sets its priority, which comes after the start: so it waits for it. */
    MUST(spawned("busy", "30") == 5 && getpriority(PRIO_PROCESS, 0) == 10 && started_by_base2h("priority") == 20);
    MUST(posix_spawn(&started, "./none", NULL, NULL, (char *[]){ "none", NULL }, environ) == ENOENT);
    MUST(getpriority(PRIO_PROCESS, 0) == 10);

    started = vfork();
    if (started == 0) {
        if (getpriority(PRIO_PROCESS, 0) != 10 || setpriority(PRIO_PROCESS, 0, -1) != 0 ||
            getpriority(PRIO_PROCESS, 0) != -10)
            _exit(99);
        execl(ITSELF, ITSELF, "busy", "10", NULL);
        _exit(98);
    }
    MUST(strcmp(end_of(started), "result 5") == 0 && getpriority(PRIO_PROCESS, 0) == 10);

    struct rlimit limit = { 1000000, 1000000 };

    started = vfork();
    if (started == 0)
        _exit(setrlimit(RLIMIT_AS, &limit) == -1 && errno == EPERM ? 7 : 8);
    MUST(strcmp(end_of(started), "result 7") == 0);

    /* exec keeps it. */
    started = vfork();
    if (started == 0) {
        execl(ITSELF, ITSELF, "keeps", NULL);
        _exit(98);
    }
    MUST(strcmp(end_of(started), "result 30") == 0);
    MUST(setpriority(PRIO_PROCESS, 0, 0) == 0);
}

/* A child in a group of its own. */
static void priority_of_group(void)
{
    posix_spawnattr_t a;
    pid_t started;

    MUST(posix_spawnattr_init(&a) == 0 && posix_spawnattr_setflags(&a, POSIX_SPAWN_SETPGROUP) == 0);

    int ends[2];
    posix_spawn_file_actions_t actions;

    MUST(pipe2(ends, O_CLOEXEC) == 0 && posix_spawn_file_actions_init(&actions) == 0);
    MUST(posix_spawn_file_actions_adddup2(&actions, ends[0], 0) == 0);
    MUST(posix_spawn(&started, ITSELF, &actions, &a, (char *[]){ "child", "wait", NULL }, environ) == 0);
    MUST(setpriority(PRIO_PGRP, (id_t)started, 1) == 0 && getpriority(PRIO_PGRP, (id_t)started) == 10);
    MUST(getpriority(PRIO_PROCESS, (id_t)started) == 10 && getpriority(PRIO_PGRP, 0) == 0);
    MUST(write(ends[1], "x", 1) == 1 && strcmp(end_of(started), "result 5") == 0);
    MUST(close(ends[0]) == 0 && close(ends[1]) == 0 && posix_spawn_file_actions_destroy(&actions) == 0);
}

#define TIMES 10

static int time_starts(void)
{
    struct timespec start, end;

    clock_gettime(CLOCK_MONOTONIC, &start);
    for (int i = 0; i < TIMES; i++)
        spawned("tell", NULL);
    clock_gettime(CLOCK_MONOTONIC, &end);
    return (int)(((end.tv_sec - start.tv_sec) * 1000000 + (end.tv_nsec - start.tv_nsec) / 1000) / TIMES);
}

static int measure(void)
{
    char line[160];

    time_starts(); /* the first start asks for what was given */

    const int usual = time_starts();

    umask(027);

    const int with_mask = time_starts();

    MUST(signal(SIGHUP, SIG_IGN) != SIG_ERR);

    const int with_signal = time_starts();

    MUST(setpriority(PRIO_PROCESS, 0, 1) == 0);

    const int with_all = time_starts();

    snprintf(line, sizeof line, "a start: %d us, with a umask %d us, with an ignored signal %d us, with a low priority too %d us",
             usual, with_mask, with_signal, with_all);
    b2h_log(line);
    return 0;
}

static int only_ours(char letter)
{
    MUST(chmod(ITSELF, 0755) == 0);
    if (letter == 'm')
        return measure();
    variable();
    priorities();
    priority_of_group();
    return 0;
}

#endif

int main(int count, char **args, char **env)
{
    if (count > 1 && args[1][0] && args[1][1])
        return child(args, env);
#ifndef ON_LINUX
    if (count > 1)
        return only_ours(args[1][0]);
#endif
    return compare();
}
