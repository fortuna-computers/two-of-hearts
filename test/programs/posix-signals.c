/* Signals with posix.1, compared with Linux (posix-compare.h). Without arguments: all that is compared. With a letter:
 * what only we have. test/kernel/posix-signals.c starts it, from /tmp. */
#ifndef ON_LINUX
#include "posix-signals-linux.h"
#define ITSELF "/tmp/posix-signals.prog"
#endif
#include "posix-compare.h"
#include "posix-children.h"

#include <setjmp.h>
#include <stdint.h>
#include <sys/resource.h>
#include <time.h>

/* ---- What the functions saw ---- */

static char seen[200];
static volatile int count;

static void note(int number)
{
    const size_t size = strlen(seen);

    snprintf(seen + size, sizeof seen - size, " %d", number);
    count = count + 1;
}

/* Since the last time. */
static const char *said_of(void)
{
    static char text[sizeof seen];

    strcpy(text, *seen ? seen : " nothing");
    *seen = '\0';
    count = 0;
    return text + 1;
}

static void sleep_for(int ms)
{
    struct timespec left = { ms / 1000, ms % 1000 * 1000000L };

    while (nanosleep(&left, &left) < 0 && errno == EINTR)
        ;
}

/* Until so many came, or for 10 s. */
static void wait_for_count(int wanted)
{
    for (int i = 0; i < 2000 && count < wanted; i++)
        sleep_for(5);
}

static void set_function(int number, void (*function)(int), int flags)
{
    struct sigaction action = { .sa_handler = function, .sa_flags = flags };

    sigemptyset(&action.sa_mask);
    MUST(sigaction(number, &action, NULL) == 0);
}

static sigset_t set_of(int first, int second)
{
    sigset_t set;

    sigemptyset(&set);
    MUST(sigaddset(&set, first) == 0 && (!second || sigaddset(&set, second) == 0));
    return set;
}

/* ---- The children ---- */

static int child_handles(void)
{
    static const int each[] = { SIGTERM, SIGINT, SIGHUP, SIGUSR1, SIGQUIT, SIGWINCH, SIGCONT };

    for (size_t i = 0; i < sizeof each / sizeof each[0]; i++)
        set_function(each[i], note, 0);
    MUST(write(1, "w", 1) == 1);
    wait_for_count(1);
    sleep_for(100); /* a second one, which shouldn't come */
    return atoi(seen) + 100 * (count - 1);
}

static int child(int argument_count, char **args)
{
    const char *word = args[1];
    const int number = argument_count > 2 ? atoi(args[2]) : 0;
    const pid_t parent = getppid();
    char byte;

    if (strcmp(word, "wait") == 0) {
        MUST(write(1, "w", 1) == 1);
        for (;;)
            sleep(100);
    }
    if (strcmp(word, "handle") == 0)
        return child_handles();
    if (strcmp(word, "raise") == 0) {
#ifdef ON_LINUX
        setrlimit(RLIMIT_CORE, &(struct rlimit){ 0, 0 });
#endif
        raise(number);
        return 0;
    }
    if (strcmp(word, "kill") == 0) /* this signal, to the parent */
        return kill(parent, number) == 0 ? 0 : 1;
    if (strcmp(word, "later") == 0) { /* the same after a while, and then a byte */
        sleep_for(150);
        if (kill(parent, number) < 0)
            return 1;
        sleep_for(150);
        return write(1, "x", 1) == 1 ? 7 : 2;
    }
    if (strcmp(word, "answer") == 0) { /* this signal for each byte */
        while (read(0, &byte, 1) == 1)
            if (kill(parent, number) < 0)
                return 1;
        return 0;
    }
    if (strcmp(word, "pipe") == 0) { /* writes what nobody reads */
        if (number)
            signal(SIGPIPE, SIG_IGN);
        read(0, &byte, 1);
        return write(1, "x", 1) == -1 && errno == EPIPE ? 5 : 6;
    }
    if (strcmp(word, "many") == 0) { /* so many of SIGUSR1 and SIGHUP */
        for (int i = 0; i < number; i++) {
            if ((kill(parent, i % 2 ? SIGUSR1 : SIGHUP) < 0 && errno != EAGAIN) || getppid() != parent)
                return 1;
            if (argument_count > 3)
                sleep_for(5);
        }
        sleep_for(700); /* the kernel keeps about 200 messages, and loses the end of a child when they are full */
        return 0;
    }
#ifndef ON_LINUX
    if (strcmp(word, "stop") == 0)
        return b2h_process_stop(parent) == OK ? 0 : 1;
    if (strcmp(word, "crash") == 0) {
        set_function(SIGSEGV, note, 0);
        *(volatile int *)(uintptr_t)8 = 1;
        return 0;
    }
#endif
    return child_acts(argument_count, args);
}

/* Its input and output: -1 for this program's. */
static pid_t start_with(int input, int output, const char *word, int number, const char *more)
{
    char text[12];
    char *const args[] = { "child", (char *)word, text, (char *)more, NULL };
    posix_spawn_file_actions_t actions;
    pid_t started;

    snprintf(text, sizeof text, "%d", number);
    MUST(posix_spawn_file_actions_init(&actions) == 0);
    MUST(input < 0 || posix_spawn_file_actions_adddup2(&actions, input, 0) == 0);
    MUST(output < 0 || posix_spawn_file_actions_adddup2(&actions, output, 1) == 0);
    MUST((errno = posix_spawn(&started, CHILD, &actions, NULL, args, environ)) == 0);
    posix_spawn_file_actions_destroy(&actions);
    return started;
}

static pid_t start(const char *word, int number)
{
    return start_with(-1, -1, word, number, NULL);
}

/* One that has said that it is ready. */
static pid_t start_ready(const char *word)
{
    int ends[2];
    char byte;

    MUST(pipe2(ends, O_CLOEXEC) == 0);

    const pid_t started = start_with(-1, ends[1], word, 0, NULL);

    MUST(close(ends[1]) == 0 && read(ends[0], &byte, 1) == 1 && close(ends[0]) == 0);
    return started;
}

/* As end_of, also if a signal comes meanwhile. */
static const char *end_after_all(pid_t started)
{
    int status;
    pid_t found;

    while ((found = waitpid(started, &status, 0)) < 0 && errno == EINTR)
        ;
    return found == started ? status_text(status) : error_name();
}

/* ---- In this program ---- */

static void sets(void)
{
    sigset_t set, other, result;

    CALL(sigemptyset(&set));
    CALL(sigaddset(&set, SIGUSR1));
    CALL(sigaddset(&set, 0));
    CALL(sigaddset(&set, 65));
    CALL(sigdelset(&set, -1));
    SAY("in it: %d %d", sigismember(&set, SIGUSR1), sigismember(&set, SIGUSR2));
    MUST(sigfillset(&other) == 0);
    SAY("full: %d %d %d", sigismember(&other, 1), sigismember(&other, 31), sigismember(&other, 64));
    CALL(sigdelset(&other, SIGUSR1));
    MUST(sigandset(&result, &set, &other) == 0);
    SAY("and: %d", sigisemptyset(&result));
    MUST(sigorset(&result, &set, &other) == 0);
    SAY("or: %d", sigismember(&result, SIGUSR1));
}

static void each_signal(void)
{
    for (int number = 1; number < 32; number++) {
        if (number == SIGKILL || number == SIGSTOP)
            continue;

        struct sigaction before, now;

        MUST(signal(number, note) == SIG_DFL);

        const int result = raise(number);

        SAY("raise %d: %d, %s", number, result, said_of());
        MUST(kill(getpid(), number) == 0);
        SAY("kill of itself %d: %s", number, said_of());
        MUST(signal(number, SIG_IGN) == note && raise(number) == 0);
        SAY("ignored %d: %s", number, said_of());
        MUST(sigaction(number, NULL, &before) == 0 && before.sa_handler == SIG_IGN);
        MUST(signal(number, SIG_DFL) == SIG_IGN && sigaction(number, NULL, &now) == 0 && now.sa_handler == SIG_DFL);
    }
    CALL(raise(0));
    CALL(raise(-1));
    CALL(raise(65));
    CALL(kill(getpid(), 0));
    CALL(kill(getpid(), 65));
    CALL(kill(999999, 0));
    CALL(kill(999999, SIGTERM));
    CALL(kill(-999999, SIGTERM));
    CALL(signal(SIGKILL, note) == SIG_ERR ? -1 : 0);
    CALL(signal(65, note) == SIG_ERR ? -1 : 0);

    struct sigaction action = { .sa_handler = note };

    CALL(sigaction(SIGSTOP, &action, NULL));
    CALL(sigaction(SIGSTOP, NULL, &action));
    CALL(sigaction(0, NULL, &action));
}

/* What ends a program by itself: the kernel says only "stopped", so the parent sees SIGTERM. */
static void by_default(void)
{
    static const int each[] = { SIGHUP, SIGINT, SIGSEGV, SIGUSR1, SIGPIPE, SIGTERM, SIGKILL, SIGCHLD, SIGWINCH, SIGURG, SIGCONT };
    int status;

    for (size_t i = 0; i < sizeof each / sizeof each[0]; i++) {
        const char *end = end_of(start("raise", each[i]));
        char ours[40];

        if (i < 7) {
            snprintf(ours, sizeof ours, "raise %d by default: signal 15", each[i]);
            SAY_OURS(ours, "raise %d by default: %s", each[i], end);
        } else {
            SAY("raise %d by default: %s", each[i], end);
        }
    }

    const pid_t paused = start("raise", SIGSTOP);

    MUST(waitpid(paused, &status, WUNTRACED) == paused);
    SAY("raise of SIGSTOP: %s", WIFSTOPPED(status) ? "paused" : status_text(status));
    MUST(kill(paused, SIGCONT) == 0);
    SAY("raise of SIGSTOP: %s", end_of(paused));
}

/* ---- The flags ---- */

static int depth, deepest;

static void again(int number)
{
    if (++depth > deepest)
        deepest = depth;
    note(number);
    if (count < 3)
        raise(number);
    depth--;
}

static void raise_other(int number)
{
    note(number);
    raise(SIGUSR2);
    note(number);
}

static siginfo_t info_seen;

static void with_info(int number, siginfo_t *info, void *context)
{
    (void)context;
    info_seen = *info;
    note(number);
}

static void flags(void)
{
    struct sigaction action = { .sa_handler = again }, before;

    sigemptyset(&action.sa_mask);
    depth = deepest = 0;
    MUST(sigaction(SIGUSR1, &action, NULL) == 0 && raise(SIGUSR1) == 0);
    SAY("raised inside itself: %s, %d deep", said_of(), deepest);
    action.sa_flags = SA_NODEFER;
    depth = deepest = 0;
    MUST(sigaction(SIGUSR1, &action, NULL) == 0 && raise(SIGUSR1) == 0);
    SAY("SA_NODEFER: %s, %d deep", said_of(), deepest);

    set_function(SIGUSR2, note, 0);
    action = (struct sigaction){ .sa_handler = raise_other };
    MUST(sigaction(SIGUSR1, &action, NULL) == 0 && raise(SIGUSR1) == 0);
    SAY("another inside: %s", said_of());
    action.sa_mask = set_of(SIGUSR2, SIGKILL);
    MUST(sigaction(SIGUSR1, &action, NULL) == 0 && raise(SIGUSR1) == 0);
    SAY("another, blocked: %s", said_of());
    MUST(sigaction(SIGUSR1, NULL, &before) == 0);
    SAY("given back: %d %d %d %#x", before.sa_handler == raise_other, sigismember(&before.sa_mask, SIGUSR2),
        sigismember(&before.sa_mask, SIGKILL), (unsigned)before.sa_flags & ~0x04000000U); /* glibc's own */

    action = (struct sigaction){ .sa_handler = note, .sa_flags = SA_RESETHAND };
    MUST(sigaction(SIGWINCH, &action, NULL) == 0 && raise(SIGWINCH) == 0 && raise(SIGWINCH) == 0);
    SAY("SA_RESETHAND: %s", said_of());
    MUST(sigaction(SIGWINCH, NULL, &before) == 0);
    SAY("SA_RESETHAND: %d", before.sa_handler == SIG_DFL);

    action = (struct sigaction){ .sa_sigaction = with_info, .sa_flags = SA_SIGINFO | SA_ONSTACK };
    MUST(sigaction(SIGUSR1, &action, NULL) == 0 && raise(SIGUSR1) == 0);
    SAY("SA_SIGINFO: %s, %d %d %d", said_of(), info_seen.si_signo, info_seen.si_code == SI_TKILL,
        info_seen.si_pid == getpid());
    MUST(kill(getpid(), SIGUSR1) == 0);
    SAY("SA_SIGINFO, kill: %s, %d %d", said_of(), info_seen.si_code == SI_USER, info_seen.si_pid == getpid());

    const pid_t child_number = start("kill", SIGUSR1);

    wait_for_count(1);
    SAY("SA_SIGINFO, a child: %s, %d %d", said_of(), info_seen.si_code == SI_USER, info_seen.si_pid == child_number);
    SAY("its end: %s", end_after_all(child_number));

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations" /* glibc's opinion */
    CALL(siginterrupt(SIGUSR1, 0));
    MUST(sigaction(SIGUSR1, NULL, &before) == 0);
    SAY("siginterrupt: %d", (before.sa_flags & SA_RESTART) != 0);
    CALL(siginterrupt(SIGUSR1, 1));
#pragma GCC diagnostic pop
    MUST(sigaction(SIGUSR1, NULL, &before) == 0);
    SAY("siginterrupt: %d", (before.sa_flags & SA_RESTART) != 0);

    static char stack[64 * 1024];
    stack_t wanted = { .ss_sp = stack, .ss_size = sizeof stack }, old;

    CALL(sigaltstack(&wanted, &old));
    SAY("no stack before: %d", old.ss_flags == SS_DISABLE);
    CALL(sigaltstack(NULL, &old));
    SAY("the stack: %d %d", old.ss_sp == stack, old.ss_size == sizeof stack);
    wanted.ss_size = 10;
    CALL(sigaltstack(&wanted, NULL));
    wanted.ss_flags = SS_DISABLE;
    CALL(sigaltstack(&wanted, NULL));
    signal(SIGUSR1, SIG_DFL);
    signal(SIGUSR2, SIG_DFL);
}

/* ---- Blocked ---- */

static const char *pending(void)
{
    static char text[100];
    sigset_t set;

    MUST(sigpending(&set) == 0);
    *text = '\0';
    for (int number = 1; number < 32; number++)
        if (sigismember(&set, number))
            snprintf(text + strlen(text), sizeof text - strlen(text), " %d", number);
    return *text ? text : " none";
}

static void masks(void)
{
    sigset_t both = set_of(SIGUSR1, SIGUSR2), one = set_of(SIGUSR1, 0), before, now, wrong = set_of(SIGKILL, SIGSTOP);
    siginfo_t info;
    int number = 0;

    set_function(SIGUSR1, note, 0);
    set_function(SIGUSR2, note, 0);
    CALL(sigprocmask(SIG_BLOCK, &both, &before));
    SAY("nothing was blocked: %d", sigisemptyset(&before));
    CALL(sigprocmask(77, &both, NULL));
    CALL(sigprocmask(77, NULL, NULL));
    MUST(raise(SIGUSR1) == 0 && raise(SIGUSR1) == 0 && raise(SIGUSR1) == 0);
    SAY("blocked: %s, waits%s", said_of(), pending());
    CALL(sigprocmask(SIG_UNBLOCK, &both, NULL));
    SAY("let through: %s, waits%s", said_of(), pending());
    CALL(sigprocmask(SIG_SETMASK, &wrong, NULL));
    MUST(sigprocmask(SIG_BLOCK, NULL, &now) == 0);
    SAY("SIGKILL can't be blocked: %d", sigisemptyset(&now));

    MUST(sigprocmask(SIG_BLOCK, &one, NULL) == 0 && raise(SIGUSR1) == 0 && signal(SIGUSR1, SIG_IGN) == note);
    SAY("ignored while it waits: waits%s", pending());
    MUST(raise(SIGUSR1) == 0);
    SAY("ignored and blocked: waits%s", pending());
    MUST(signal(SIGUSR1, note) == SIG_IGN && sigprocmask(SIG_UNBLOCK, &one, NULL) == 0);
    SAY("with a function again: %s", said_of());

    /* By another program. */
    MUST(sigprocmask(SIG_BLOCK, &both, NULL) == 0);
    SAY("two children: %s", end_of(start("kill", SIGUSR1)));
    SAY("two children: %s", end_of(start("kill", SIGUSR1)));
    sleep_for(50);
    SAY("blocked: %s, waits%s", said_of(), pending());
    MUST(sigemptyset(&now) == 0);
    CALL(sigsuspend(&now));
    SAY("sigsuspend: %s, waits%s", said_of(), pending());
    MUST(sigprocmask(SIG_BLOCK, NULL, &now) == 0);
    SAY("blocked as before: %d %d", sigismember(&now, SIGUSR1), sigismember(&now, SIGUSR2));

    pid_t later = start("later", SIGUSR2);

    MUST(sigemptyset(&now) == 0);
    CALL(sigsuspend(&now));
    SAY("sigsuspend, and then it came: %s", said_of());
    SAY("its end: %s", end_of(later));

    /* Taken, without a function. */
    MUST(raise(SIGUSR2) == 0);
    CALL(sigwait(&both, &number));
    SAY("sigwait: %d, %s", number, said_of());
    later = start("later", SIGUSR1);
    CALL(sigwaitinfo(&both, &info));
    SAY("sigwaitinfo: %d %d %d, %s", info.si_signo, info.si_code == SI_USER, info.si_pid == later, said_of());
    SAY("its end: %s", end_of(later));
    CALL(sigtimedwait(&both, &info, &(struct timespec){ 0, 20000000 }));
    CALL(sigtimedwait(&both, &info, &(struct timespec){ 0, 0 }));
    CALL(sigtimedwait(&both, &info, &(struct timespec){ 0, -1 }));
    MUST(raise(SIGUSR1) == 0);
    CALL(sigtimedwait(&both, NULL, &(struct timespec){ 0, 0 }));
    MUST(sigprocmask(SIG_UNBLOCK, &both, NULL) == 0);
    later = start("later", SIGUSR1);
    CALL(sigwaitinfo(&(sigset_t){ 0 }, &info)); /* another one came */
    SAY("its end: %s", end_after_all(later));
    said_of();
    later = start("later", SIGUSR1);
    CALL(pause());
    SAY("pause: %s", said_of());
    SAY("its end: %s", end_after_all(later));
    signal(SIGUSR1, SIG_DFL);
    signal(SIGUSR2, SIG_DFL);
}

/* ---- Between programs ---- */

static void from_children(void)
{
    static const int each[] = { SIGTERM, SIGINT, SIGHUP, SIGUSR1, SIGQUIT, SIGWINCH, SIGCONT, SIGTERM };

    for (size_t i = 0; i < sizeof each / sizeof each[0]; i++) {
        set_function(each[i], note, 0);

        const char *end = end_after_all(start("kill", each[i]));

        wait_for_count(1);
        sleep_for(20); /* a second one, which shouldn't come */
        SAY("from a child: %s, %s", said_of(), end);
    }
    for (size_t i = 0; i < sizeof each / sizeof each[0]; i++)
        set_function(each[i], SIG_IGN, 0);
    for (size_t i = 0; i < 4; i++)
        SAY("ignored, from a child: %s", end_of(start("kill", each[i])));
    sleep_for(50);
    for (size_t i = 0; i < sizeof each / sizeof each[0]; i++)
        set_function(each[i], SIG_DFL, 0);
}

static void to_children(void)
{
    static const int handled[] = { SIGTERM, SIGINT, SIGHUP, SIGUSR1, SIGQUIT, SIGWINCH, SIGCONT };
    static const int ends[] = { SIGTERM, SIGINT, SIGHUP, SIGUSR1, SIGUSR2, SIGPIPE, SIGKILL };
    int status;
    pid_t one;

    for (size_t i = 0; i < sizeof handled / sizeof handled[0]; i++) {
        one = start_ready("handle");
        MUST(kill(one, handled[i]) == 0);
        SAY("a child with a function for %d: %s", handled[i], end_of(one));
    }
    for (size_t i = 0; i < sizeof ends / sizeof ends[0]; i++) {
        one = start_ready("wait");
        MUST(kill(one, SIGWINCH) == 0 && kill(one, 0) == 0 && kill(one, ends[i]) == 0);
        SAY("a child without one for %d: %s", ends[i], end_of(one));
        CALL(kill(one, 0));
    }
    one = start_ready("wait");
    MUST(kill(one, SIGSTOP) == 0 && waitpid(one, &status, WUNTRACED) == one);
    SAY("SIGSTOP: %s", status_text(status));
    MUST(kill(one, SIGCONT) == 0 && waitpid(one, &status, WCONTINUED) == one);
    SAY("SIGCONT: %s", status_text(status));
    MUST(setpgid(one, one) == 0 || errno == EACCES);
    MUST(kill(one, SIGKILL) == 0 && waitpid(one, &status, 0) == one);
    SAY("its end: %s", status_text(status));

    one = start("exit", 3);
    sleep_for(300);
    SAY("one that has ended, not waited for: %d", kill(one, SIGTERM));
    SAY("its end: %s", end_of(one));

    /* A group of two. */
    posix_spawnattr_t attributes;
    pid_t each[2];

    MUST(posix_spawnattr_init(&attributes) == 0);
    MUST(posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP) == 0);
    for (int i = 0; i < 2; i++) {
        MUST(posix_spawnattr_setpgroup(&attributes, i ? each[0] : 0) == 0);
        MUST(posix_spawn(&each[i], CHILD, NULL, &attributes, (char *[]){ "child", "wait", NULL }, environ) == 0);
    }
    CALL(killpg(each[0], 0));
    CALL(kill(-each[0], SIGHUP));
    SAY("the group: %s", end_of(each[0]));
    SAY("the group: %s", end_of(each[1]));
    CALL(killpg(each[0], SIGHUP));
    CALL(killpg(-5, SIGHUP));

    /* The own one, which has this program too. */
    MUST(setpgid(0, 0) == 0);
    set_function(SIGHUP, note, SA_RESTART);
    one = start_ready("wait");
    CALL(kill(0, SIGHUP));
    SAY("the own group: %s, %s", said_of(), end_of(one));
    CALL(killpg(getpgrp(), SIGHUP));
    SAY("the own group: %s", said_of());
    signal(SIGHUP, SIG_DFL);
}

/* ---- Waits that end ---- */

static void waits(void)
{
    char byte;
    int ends[2], status;
    struct timespec left;
    pid_t later;

    for (int i = 0; i < 3; i++) {
        static const char *const what[] = { "a function", "SA_RESTART", "ignored" };

        set_function(SIGUSR1, i == 2 ? SIG_IGN : note, i == 1 ? SA_RESTART : 0);

        MUST(pipe2(ends, O_CLOEXEC) == 0);
        later = start_with(-1, ends[1], "later", SIGUSR1, NULL);
        errno = 0;
        SAY("read, %s: %s", what[i], RESULT(read(ends[0], &byte, 1)));
        SAY("its end: %s", end_after_all(later));
        said_of();

        later = start("later", SIGUSR1);
        SAY("waitpid, %s: %d", what[i], waitpid(later, &status, 0) == later);
        if (i == 0)
            SAY("waitpid again: %s", end_of(later));

        later = start("later", SIGUSR1);
        SAY("waitpid of the group, %s: %d", what[i], waitpid(0, &status, 0) == later);
        if (i == 0)
            SAY("waitpid again: %s", end_of(later));
        said_of();

        later = start("later", SIGUSR1);
        SAY("nanosleep, %s: %s", what[i], RESULT(nanosleep(&(struct timespec){ 1, 0 }, &left)));
        SAY("the time left: %d", i == 2 || (left.tv_sec == 0 && left.tv_nsec > 200000000));
        SAY("its end: %s", end_after_all(later));
        said_of();
        MUST(close(ends[0]) == 0 && close(ends[1]) == 0);
    }
    set_function(SIGUSR1, note, 0);
    later = start("later", SIGUSR1);
    SAY("sleep: %u", sleep(3));
    SAY("its end: %s", end_after_all(later));

    /* A child that ends doesn't end a sleep, unless SIGCHLD has a function. */
    later = start("exit", 0);
    SAY("sleep while a child ends: %u", sleep(1));
    SAY("its end: %s", end_of(later));
    set_function(SIGCHLD, note, 0);
    said_of();
    later = start_with(-1, -1, "later", SIGWINCH, NULL);
    SAY("with a function for SIGCHLD: %u", sleep(3));
    SAY("its end: %s", end_after_all(later));
    said_of();
    signal(SIGCHLD, SIG_DFL);
    signal(SIGUSR1, SIG_DFL);
}

/* ---- SIGCHLD ---- */

static volatile int reaped, sum;

static void reap(int number)
{
    const int kept_errno = errno;
    int status;

    (void)number;
    count = count + 1;
    while (waitpid(-1, &status, WNOHANG) > 0) {
        reaped = reaped + 1;
        sum = sum + WEXITSTATUS(status);
    }
    errno = kept_errno;
}

static void children(void)
{
    struct sigaction action = { .sa_sigaction = with_info, .sa_flags = SA_SIGINFO | SA_RESTART };
    int status;
    pid_t one;

    set_function(SIGCHLD, reap, SA_RESTART);
    for (int i = 1; i <= 4; i *= 2)
        start("exit", i);
    for (int i = 0; i < 2000 && reaped < 3; i++)
        sleep_for(5);
    SAY("all three: %d %d %d", reaped, sum, count >= 1 && count <= 3);
    CALL(waitpid(-1, &status, 0));
    said_of();

    MUST(sigaction(SIGCHLD, &action, NULL) == 0);
    one = start("exit", 9);
    SAY("waitpid too: %s", end_of(one));
    wait_for_count(1);
    SAY("its end: %s, %d %d %d", said_of(), info_seen.si_pid == one, info_seen.si_code == CLD_EXITED, info_seen.si_status);
    one = start_ready("wait");
    MUST(kill(one, SIGSTOP) == 0);
    wait_for_count(1);
    SAY("paused: %s, %d %d", said_of(), info_seen.si_code == CLD_STOPPED, info_seen.si_status);
    MUST(kill(one, SIGCONT) == 0);
    wait_for_count(1);
    SAY("goes on: %s, %d %d", said_of(), info_seen.si_code == CLD_CONTINUED, info_seen.si_status);
    MUST(kill(one, SIGHUP) == 0);
    wait_for_count(1);
    SAY("stopped: %s, %d %d", said_of(), info_seen.si_code == CLD_KILLED, info_seen.si_status);
    SAY("its end: %s", end_of(one));
    action.sa_flags |= SA_NOCLDSTOP;
    MUST(sigaction(SIGCHLD, &action, NULL) == 0);
    one = start_ready("wait");
    MUST(kill(one, SIGSTOP) == 0 && waitpid(one, &status, WUNTRACED) == one && kill(one, SIGCONT) == 0);
    sleep_for(50);
    SAY("SA_NOCLDSTOP: %s", said_of());
    MUST(kill(one, SIGKILL) == 0);
    SAY("its end: %s", end_of(one));
    wait_for_count(1);
    SAY("its end: %s", said_of());
    signal(SIGCHLD, SIG_DFL);
}

/* ---- SIGPIPE ---- */

static void pipes(void)
{
    int ends[2], start_it[2];

    for (int ignored = 0; ignored < 2; ignored++) {
        MUST(pipe2(ends, O_CLOEXEC) == 0 && pipe2(start_it, O_CLOEXEC) == 0);

        const pid_t writer = start_with(start_it[0], ends[1], "pipe", ignored, NULL);

        MUST(close(ends[0]) == 0 && close(ends[1]) == 0 && close(start_it[0]) == 0 && close(start_it[1]) == 0);

        const char *end = end_of(writer);

        if (ignored)
            SAY("nobody reads, ignored: %s", end);
        else
            SAY_OURS("nobody reads: signal 15", "nobody reads: %s", end); /* its parent can't know which */
    }
    MUST(pipe2(ends, O_CLOEXEC) == 0 && close(ends[0]) == 0);
    set_function(SIGPIPE, note, 0);
    CALL(write(ends[1], "x", 1));
    SAY("with a function: %s", said_of());

    FILE *file = fdopen(ends[1], "w");

    MUST(file && fputs("text", file) >= 0);
    CALL(fflush(file));
    SAY("by stdio: %s", said_of());
    fclose(file);
    said_of();
    signal(SIGPIPE, SIG_DFL);
}

/* ---- Jumps ---- */

static sigjmp_buf place;

static void leave(int number)
{
    note(number);
    siglongjmp(place, count);
}

static void jumps(void)
{
    const sigset_t one = set_of(SIGUSR2, 0);
    sigset_t now;
    int to_child[2];
    volatile int times = 0;
    volatile unsigned calculated = 0;

    MUST(pipe2(to_child, O_CLOEXEC) == 0);

    const pid_t answers = start_with(to_child[0], -1, "answer", SIGUSR1, NULL);

    MUST(close(to_child[0]) == 0);
    set_function(SIGUSR1, leave, 0);
    while (times < 100) {
        if (sigsetjmp(place, 1) == 0) {
            MUST(write(to_child[1], "x", 1) == 1);
            for (;;)
                calculated = calculated + 1;
        }
        times = times + 1;
    }
    *seen = '\0';
    count = 0;
    MUST(sigprocmask(SIG_BLOCK, NULL, &now) == 0);
    SAY("out of a calculation: %d times, nothing blocked: %d", times, sigisemptyset(&now));
    MUST(close(to_child[1]) == 0);
    SAY("its end: %s", end_of(answers));

    /* What was blocked is so again, or not. */
    for (volatile int kept = 0; kept < 2; kept++) {
        MUST(sigemptyset(&now) == 0 && sigprocmask(SIG_SETMASK, &now, NULL) == 0);

        const int result = sigsetjmp(place, kept);

        if (result == 0) {
            MUST(sigprocmask(SIG_BLOCK, &one, NULL) == 0);
            siglongjmp(place, 0);
        }
        MUST(sigprocmask(SIG_BLOCK, NULL, &now) == 0);
        SAY("sigsetjmp with %d: %d, blocked: %d", kept, result, sigismember(&now, SIGUSR2));
    }
    MUST(sigemptyset(&now) == 0 && sigprocmask(SIG_SETMASK, &now, NULL) == 0);
    signal(SIGUSR1, SIG_DFL);
}

/* ---- The rest ---- */

static volatile bool left;

static void set_left(int number)
{
    (void)number;
    left = true;
}

static void others(void)
{
    volatile unsigned calculated = 0;
    struct sigaction now;
    sigset_t set = set_of(SIGUSR2, 0), blocked;

    set_function(SIGUSR1, set_left, 0);

    const pid_t later = start("later", SIGUSR1);

    while (!left)
        calculated = calculated + 1;
    SAY("out of a calculation: %s", end_after_all(later));

    /* What vfork's child changes is only its own. */
    const pid_t none = vfork();

    if (none == 0) {
        signal(SIGUSR1, SIG_IGN);
        sigprocmask(SIG_BLOCK, &set, NULL);
        _exit(4);
    }
    SAY("vfork: %s", end_of(none));
    MUST(sigaction(SIGUSR1, NULL, &now) == 0 && sigprocmask(SIG_BLOCK, NULL, &blocked) == 0);
    SAY("vfork: %d %d", now.sa_handler == set_left, sigisemptyset(&blocked));
    signal(SIGUSR1, SIG_DFL);
}

static void messages(void)
{
    const int kept = dup(2), file = open("errors", O_RDWR | O_CREAT | O_TRUNC, 0644);

    MUST(kept > 2 && file > 2 && dup2(file, 2) == 2);
    psignal(SIGHUP, "text");
    psignal(SIGUSR1, NULL);
    fflush(stderr);
    MUST(dup2(kept, 2) == 2 && close(kept) == 0 && close(file) == 0);
    SAY("psignal: %s", text_of("errors"));
    MUST(unlink("errors") == 0);
}

static int compare(void)
{
    compare_begin();
    children_begin();
    sets();
    each_signal();
    by_default();
    flags();
    masks();
    from_children();
    to_children();
    waits();
    children();
    pipes();
    jumps();
    others();
    messages();
    children_end();
    return compare_end();
}

/* ---- Only ours ---- */

#ifndef ON_LINUX

/* For test/kernel/posix-signals.c, which then sends "stop", as Ctrl-C does. */
static void say_waiting(void)
{
    b2h_log("waiting");
}

static int ctrl_c(void)
{
    struct sigaction action = { .sa_sigaction = with_info, .sa_flags = SA_SIGINFO };

    MUST(sigaction(SIGINT, &action, NULL) == 0);
    say_waiting();
    MUST(pause() == -1 && errno == EINTR && strcmp(said_of(), "2") == 0);
    MUST(info_seen.si_signo == SIGINT && info_seen.si_pid == 0 && info_seen.si_code == SI_KERNEL);
    return 0;
}

/* Also if it never comes back to the library. */
static int default_while_listening(void)
{
    volatile unsigned calculated = 0;

    signal(SIGUSR1, note);
    say_waiting();
    while (count == 0)
        calculated = calculated + 1;
    return 1;
}

/* Its `signals` stays closed, so "stop" ends it without any code. */
static int asks_nothing(void)
{
    struct sigaction before;
    sigset_t none;

    sigemptyset(&none);
    MUST(signal(SIGCHLD, SIG_IGN) == SIG_DFL && signal(SIGINT, SIG_DFL) == SIG_DFL);
    MUST(sigaction(SIGHUP, NULL, &before) == 0 && sigprocmask(SIG_SETMASK, &none, NULL) == 0);
    say_waiting();
    for (;;)
        sleep(100);
}

static int by_base2h(void)
{
    signal(SIGTERM, note);
    MUST(strcmp(end_after_all(start("stop", 0)), "result 0") == 0);
    wait_for_count(1);
    MUST(strcmp(said_of(), "15") == 0);
    MUST(strcmp(end_of(start("crash", 0)), "signal 11") == 0); /* its function for SIGSEGV never runs */
    MUST(kill(-1, 0) == -1 && errno == EPERM);
    return 0;
}

static void slow(int number)
{
    (void)number;
    count = count + 1;
    sleep_for(count == 1 ? 300 : 1);
}

static int many(void)
{
    set_function(SIGUSR1, slow, SA_RESTART);
    set_function(SIGHUP, slow, SA_RESTART);

    MUST(strcmp(end_of(start("many", 200)), "result 0") == 0);
    sleep_for(50);
    MUST(count >= 2 && count <= 200);
    return 0;
}

static volatile int wrong;

static void uses_all(int number)
{
    char text[20];
    void *memory = malloc(100);
    const int file = open("/dev/null", O_RDWR);

    if (!memory || file < 0 || write(file, text, (size_t)snprintf(text, sizeof text, "%d", number)) < 1 ||
        close(file) != 0 || (waitpid(-1, NULL, WNOHANG) < 0 && errno != ECHILD) || kill(getpid(), 0) != 0)
        wrong = __LINE__;
    free(memory);
    count = count + 1;
}

/* The function calls what the program was just in the middle of. */
static int in_the_middle(void)
{
    FILE *file = fopen("/dev/null", "w");

    set_function(SIGUSR1, uses_all, SA_RESTART);
    set_function(SIGHUP, uses_all, SA_RESTART);
    MUST(file);

    const pid_t sender = start_with(-1, -1, "many", 200, "slowly");

    /* Until its end was told, here or to the function. */
    for (int i = 0; i % 100 || kill(sender, 0) == 0; i++) {
        void *memory = malloc((size_t)(i % 3000));
        const int copy = dup(0);

        MUST(memory && copy > 2 && close(copy) == 0 && fprintf(file, "%d\n", i) > 0);
        if (i % 500 == 0)
            end_of(start("exit", 0)); /* or the function has it */
        if (i % 100 == 0)
            waitpid(-1, NULL, WNOHANG);
        free(memory);
    }
    MUST(fclose(file) == 0 && !wrong && count > 20);
    return 0;
}

static void waits_inside(int number)
{
    (void)number;
    if (waitpid(-1, NULL, 0) != -1 || errno != EDEADLK || waitpid(0, NULL, 0) != -1 || errno != EDEADLK)
        wrong = __LINE__;
    count = count + 1;
}

static int wait_inside(void)
{
    set_function(SIGUSR1, waits_inside, 0);

    const pid_t later = start("later", SIGUSR1);

    wait_for_count(1);
    MUST(count == 1 && !wrong && strcmp(end_after_all(later), "result 7") == 0);
    return 0;
}

static uintptr_t function_stack;

static void note_stack(int number)
{
    function_stack = (uintptr_t)&number;
}

static void in_thread(void *data)
{
    int *result = data;
    const bool refused = signal(SIGUSR2, note) == SIG_ERR && errno == EINVAL;

    signal(SIGUSR1, SIG_DFL);
    *result = refused ? 1 : 0;
}

static void raise_in_thread(void *data)
{
    int *result = data;

    raise(SIGUSR1);
    *result = (uintptr_t)&result - function_stack < 4096; /* it ran here, and not in the main thread */
}

static int threads(void)
{
    int number, result = 0;

    MUST(b2h_thread_start(in_thread, &result, &number) == OK && b2h_thread_wait(number, FOREVER) == OK && result == 1);
    signal(SIGUSR1, note_stack);
    result = 0;
    MUST(b2h_thread_start(raise_in_thread, &result, &number) == OK);
    MUST(b2h_thread_wait(number, FOREVER) == OK && result == 1);
    return 0;
}

static int64_t now_us(void)
{
    int64_t us;

    MUST(b2h_clock_uptime(&us) == OK);
    return us;
}

static int64_t time_dup2(void)
{
    const int64_t begin = now_us();

    for (int i = 0; i < 10000; i++)
        MUST(dup2(0, 5) == 5);
    return now_us() - begin;
}

/* What listening to signals costs. */
static int times(void)
{
    char text[200];
    const int64_t before = time_dup2();

    signal(SIGUSR1, set_left);

    const int64_t after = time_dup2(), begin = now_us();

    for (int i = 0; i < 1000; i++)
        raise(SIGUSR1);
    snprintf(text, sizeof text, "10,000 times dup2: %d us, %d with a function for a signal; raise: %d us for 1,000",
             (int)before, (int)after, (int)(now_us() - begin));
    b2h_log(text);
    return 0;
}

static int only_ours(char letter)
{
    if (strchr("bqmw", letter)) {
        MUST(symlink(ITSELF, "/tmp/child") == 0 && chdir("/tmp") == 0);

        const int result = letter == 'b' ? by_base2h() : letter == 'q' ? many() : letter == 'm' ? in_the_middle() : wait_inside();

        MUST(unlink("/tmp/child") == 0);
        return result;
    }
    switch (letter) {
    case 'i': return ctrl_c();
    case 'd': return default_while_listening();
    case 'n': return asks_nothing();
    case 't': return threads();
    case 'T': return times();
    default: return 99;
    }
}

#endif

int main(int argument_count, char **args)
{
    if (argument_count > 1 && strcmp(args[0], "child") == 0)
        return child(argument_count, args);
#ifndef ON_LINUX
    if (argument_count > 1 && args[1][0])
        return only_ours(args[1][0]);
#endif
    return compare();
}
