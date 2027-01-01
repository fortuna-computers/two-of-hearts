/* Starting programs and waiting for them with posix.1, compared with Linux (posix-compare.h). Without arguments: all
 * that is compared. With a letter: what only we have. test/kernel/posix.c starts it, from /tmp. */
#ifndef ON_LINUX
#include "posix-programs-linux.h"
#define ITSELF "/tmp/posix-programs.prog"
#endif
#include "posix-compare.h"
#include "posix-children.h"

#include <sched.h>
#include <stdint.h>
#include <sys/resource.h>

#define MANY (1024 * 1024)

static char *no_env[] = { NULL };
static char *own_path[] = { "WORD=given", "PATH=.", NULL };

/* ---- What the children do that only these tests need ---- */

/* Says that it is there, and goes on until somebody ends it. */
static int child_waits(void)
{
    MUST(write(1, "w", 1) == 1);
    for (;;)
        sleep(100);
}

static int child_crashes(void)
{
    const struct rlimit no_file = { 0, 0 };

    (void)no_file;
#ifdef ON_LINUX
    setrlimit(RLIMIT_CORE, &no_file);
#endif
    *(volatile int *)(uintptr_t)8 = 1;
    return 0;
}

static int child_writes(size_t size)
{
    char piece[1000];

    for (size_t i = 0; i < sizeof piece; i++)
        piece[i] = (char)(i % 251);
    for (size_t done = 0; done < size; done += sizeof piece)
        if (write(1, piece, sizeof piece) != (ssize_t)sizeof piece)
            return 1;
    return 0;
}

#ifndef ON_LINUX
static int child_between(void);
#endif

static int child(int count, char **args)
{
    const char *word = args[1];

    if (strcmp(word, "wait") == 0)
        return child_waits();
    if (strcmp(word, "crash") == 0)
        return child_crashes();
    if (strcmp(word, "both") == 0)
        return write(1, "out", 3) + write(2, "err", 3) == 6 ? 0 : 1;
    if (strcmp(word, "write") == 0)
        return child_writes((size_t)atol(args[2]));
    if (strcmp(word, "exec") == 0) { /* this program turns into another, with the same number */
        char number[12];

        snprintf(number, sizeof number, "%d", (int)getpid());
        if (execl(args[0], "turned", "number", number, NULL) < 0)
            return 50;
    }
    if (strcmp(word, "exec-say") == 0) {
        MUST(execl("./none", "x", NULL) == -1 && errno == ENOENT && fcntl(5, F_SETFD, 0) == 0);
        execle(args[0], "turned", "say", NULL, own_path);
        return 51;
    }
#ifndef ON_LINUX
    if (strcmp(word, "middle") == 0)
        return child_between();
#endif
    return child_acts(count, args);
}

/* ---- posix_spawn ---- */

/* The error by its name, and how the child ended. */
static const char *spawn_text(int error, pid_t started)
{
    errno = error;
    return error ? error_name() : end_of(started);
}

static const char *run(const char *path, const posix_spawn_file_actions_t *actions, char *const args[],
                       char *const env[])
{
    pid_t started = -5;
    const int error = posix_spawn(&started, path, actions, NULL, args, env);

    MUST(error ? started == -5 : started > 0);
    return spawn_text(error, started);
}

static const char *run_by_name(const char *name, char *const args[], char *const env[])
{
    pid_t started;
    const int error = posix_spawnp(&started, name, NULL, NULL, args, env);

    return spawn_text(error, started);
}

static void results(void)
{
    static char *const each[] = { "0", "7", "255", "256" };

    for (size_t i = 0; i < sizeof each / sizeof each[0]; i++)
        SAY("exit %s: %s", each[i], run(CHILD, NULL, (char *[]){ "child", "exit", each[i], NULL }, environ));
    MUST(posix_spawn(NULL, CHILD, NULL, NULL, (char *[]){ "child", "exit", "3", NULL }, environ) == 0);

    int status;

    MUST(wait(&status) > 0);
    SAY("its number wasn't asked for: %s", status_text(status));
}

static posix_spawn_file_actions_t actions;

static char *const say_args[] = { "child", "say", "a b", NULL };

#define ACTION(call) MUST(posix_spawn_file_actions_##call == 0)

static void begin_actions(void)
{
    ACTION(init(&actions));
}

/* `say`, whose output an action has sent to the file `out`. */
static void say_after_actions(const char *what, char *const env[])
{
    const char *end = run(CHILD, &actions, say_args, env);

    SAY("%s: %s", what, end);
    SAY("%s: %s", what, text_of("out"));
    ACTION(destroy(&actions));
}

static void file_actions(void)
{
    begin_actions();
    ACTION(addopen(&actions, 1, "out", O_WRONLY | O_CREAT | O_TRUNC, 0644));
    say_after_actions("addopen", no_env);

    int file = open("out", O_WRONLY | O_CREAT | O_TRUNC, 0644), kept = open("/dev/null", O_RDONLY),
        closed = open("/dev/null", O_RDONLY | O_CLOEXEC);

    MUST(file == 3 && kept == 4 && closed == 5);
    begin_actions();
    ACTION(adddup2(&actions, file, 1));
    say_after_actions("adddup2", own_path);

    begin_actions();
    ACTION(addopen(&actions, 1, "out", O_WRONLY | O_CREAT | O_TRUNC, 0644));
    ACTION(addclose(&actions, file));
    ACTION(addclose(&actions, 17)); /* not open */
    ACTION(adddup2(&actions, kept, 9));
    ACTION(addclose(&actions, kept));
    ACTION(adddup2(&actions, closed, closed)); /* only takes the mark away */
    say_after_actions("several", no_env);
    SAY("here: %d %d %d", fcntl(file, F_GETFD), fcntl(kept, F_GETFD), fcntl(closed, F_GETFD));
    CALL(fcntl(9, F_GETFD));

    MUST(ftruncate(file, 0) == 0 && lseek(file, 0, SEEK_SET) == 0);

    /* 2>&1 >out: the errors go where the output went before. */
    begin_actions();
    ACTION(adddup2(&actions, file, 1));
    ACTION(adddup2(&actions, 1, 2));
    ACTION(addopen(&actions, 1, "other", O_WRONLY | O_CREAT | O_TRUNC, 0644));
    SAY("2>&1 >other: %s", run(CHILD, &actions, (char *[]){ "child", "both", NULL }, environ));
    SAY("2>&1 >other: %s", text_of("out"));
    SAY("2>&1 >other: %s", text_of("other"));
    ACTION(destroy(&actions));
    MUST(close(file) == 0 && close(kept) == 0 && close(closed) == 0);

    MUST(mkdir("inside", 0755) == 0);
    begin_actions();
    ACTION(addchdir_np(&actions, "inside"));
    ACTION(addopen(&actions, 1, "../out", O_WRONLY | O_CREAT | O_TRUNC, 0644));
    SAY("addchdir: %s", run("../child", &actions, say_args, no_env));
    SAY("addchdir: %s", text_of("out"));
    ACTION(destroy(&actions));
    MUST((file = open("inside", O_RDONLY | O_DIRECTORY)) == 3);
    begin_actions();
    ACTION(addfchdir_np(&actions, file));
    ACTION(addopen(&actions, 1, "../out", O_WRONLY | O_CREAT | O_TRUNC, 0644));
    ACTION(addclose(&actions, file)); /* we don't hand over folders */
    SAY("addfchdir: %s", run("../child", &actions, say_args, no_env));
    SAY("addfchdir: %s", text_of("out"));
    ACTION(destroy(&actions));
    MUST(close(file) == 0 && rmdir("inside") == 0 && unlink("other") == 0);
}

static void wrong_actions(void)
{
    begin_actions();
    SAY("a number under 0: %d %d %d", posix_spawn_file_actions_addclose(&actions, -1) == EBADF,
        posix_spawn_file_actions_adddup2(&actions, -1, 1) == EBADF,
        posix_spawn_file_actions_addopen(&actions, -1, "x", 0, 0) == EBADF);
    ACTION(addopen(&actions, 1, "made", O_WRONLY | O_CREAT, 0644));
    ACTION(adddup2(&actions, 15, 1));
    SAY("dup2 of what isn't open: %s", run(CHILD, &actions, say_args, no_env));
    CALL(unlink("made"));
    ACTION(destroy(&actions));
    begin_actions();
    ACTION(addopen(&actions, 0, "none", O_RDONLY, 0));
    SAY("open of what isn't there: %s", run(CHILD, &actions, say_args, no_env));
    ACTION(destroy(&actions));
    begin_actions();
    ACTION(addchdir_np(&actions, "none"));
    SAY("chdir to what isn't there: %s", run(CHILD, &actions, say_args, no_env));
    ACTION(destroy(&actions));
    CALL(access("child", F_OK)); /* the folder is the same */
}

static void attributes(void)
{
    posix_spawnattr_t a;
    short flags = 99;
    pid_t group = 99, started;
    sigset_t set, got;
    struct sched_param values = { .sched_priority = 7 }, values_got;
    int policy = 99;

    memset(&set, 0, sizeof set);
    memset(&got, 1, sizeof got);
    *(unsigned char *)&set = 0x12;
    MUST(posix_spawnattr_init(&a) == 0 && posix_spawnattr_getflags(&a, &flags) == 0);
    MUST(posix_spawnattr_getpgroup(&a, &group) == 0);
    SAY("attributes at the start: %d %d", flags, (int)group);
    SAY("flags that aren't there: %d", posix_spawnattr_setflags(&a, 0x4000) == EINVAL);
    MUST(posix_spawnattr_setsigmask(&a, &set) == 0 && posix_spawnattr_getsigmask(&a, &got) == 0);
    SAY("the mask: %#x", *(unsigned char *)&got);
    MUST(posix_spawnattr_setsigdefault(&a, &set) == 0 && posix_spawnattr_getsigdefault(&a, &got) == 0);
    SAY("the defaults: %#x", *(unsigned char *)&got);
    MUST(posix_spawnattr_setschedparam(&a, &values) == 0 && posix_spawnattr_getschedparam(&a, &values_got) == 0);
    MUST(posix_spawnattr_setschedpolicy(&a, SCHED_OTHER) == 0 && posix_spawnattr_getschedpolicy(&a, &policy) == 0);
    SAY("the priority: %d %d", values_got.sched_priority, policy);

    /* A group of its own, and then another child in the same. */
    MUST(posix_spawnattr_setflags(&a, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGDEF) == 0);
    MUST(posix_spawn(&started, CHILD, NULL, &a, (char *[]){ "child", "exit", "1", NULL }, environ) == 0);
    SAY("a new group: %d", getpgid(started) == started);

    pid_t second;

    MUST(posix_spawnattr_setpgroup(&a, started) == 0);
    MUST(posix_spawn(&second, CHILD, NULL, &a, (char *[]){ "child", "exit", "2", NULL }, environ) == 0);
    SAY("in the same: %d", getpgid(second) == started);

    int status, sum = 0;

    for (int i = 0; i < 2; i++) {
        MUST(waitpid(-started, &status, 0) > 0);
        sum += WEXITSTATUS(status);
    }
    SAY("both ended: %d", sum);
    CALL(waitpid(-started, &status, 0));
    errno = posix_spawn(&second, CHILD, NULL, &a, (char *[]){ "child", "exit", "2", NULL }, environ);
    SAY("a group that is gone: %s", error_name());
    MUST(posix_spawnattr_destroy(&a) == 0);
}

/* ---- Which file ---- */

static void wrong_files(void)
{
    char *const args[] = { "x", NULL };

    make_text("text", "echo never\n", 0755);
    make_text("not-marked", "#!./child say\n", 0644);
    make_text("empty", "", 0755);
    make_text("no-name", "#!  \n", 0755);
    SAY("not there: %s", run("./none", NULL, args, environ));
    SAY("no name: %s", run("", NULL, args, environ));
    SAY("under a file: %s", run("text/x", NULL, args, environ));
    SAY("not executable: %s", run("./not-marked", NULL, args, environ));
    SAY("a folder: %s", run(".", NULL, args, environ));
    SAY("a device: %s", run("/dev/null", NULL, args, environ));
    SAY("text: %s", run("./text", NULL, args, environ));
    SAY("empty: %s", run("./empty", NULL, args, environ));
    SAY("only #!: %s", run("./no-name", NULL, args, environ));
    CALL(execv("./none", args));
    CALL(execv("./not-marked", args));
    CALL(execv("./text", args));
    CALL(execvp("none-in-path", args));
    CALL(waitpid(-1, NULL, 0));
    MUST(unlink("not-marked") == 0 && unlink("empty") == 0 && unlink("no-name") == 0 && unlink("text") == 0);
}

/* A file with this first line, started with an argument. Its output: the line that `say` writes. */
static void script(const char *first_line)
{
    char text[400];
    const char *end;

    snprintf(text, sizeof text, "%s\nmore\n", first_line);
    make_text("script", text, 0755);
    make_text("out", "", 0644);
    begin_actions();
    ACTION(addopen(&actions, 1, "out", O_WRONLY | O_TRUNC, 0));
    end = run("./script", &actions, (char *[]){ "its-name", "say", "last", NULL }, own_path);
    SAY("%.60s: %s", first_line, end);
    SAY("%.60s: %s", first_line, text_of("out"));
    ACTION(destroy(&actions));
}

static void scripts(void)
{
    script("#!./child say");
    script("#! ./child  say"); /* with spaces */
    script("#!\t./child\tsay  two words \t");
    script("#!./child"); /* the path of the script is then the word of the child */
    script("#!./none");
    script("#!./script"); /* itself */
    script("#!/usr/bin/env child");

    /* One that starts another, up to what Linux allows too. */
    make_text("second", "#!./child say\n", 0755);
    script("#!./second of-second");
    make_text("third", "#!./second\n", 0755);
    script("#!./third");
    MUST(unlink("second") == 0 && unlink("third") == 0 && unlink("script") == 0);
}

static void by_name(void)
{
    char *const args[] = { "x", "exit", "4", NULL };

    MUST(mkdir("first", 0755) == 0 && mkdir("second", 0755) == 0 && symlink("../child", "second/tool") == 0);
    make_text("first/marked", "x", 0644);
    MUST(setenv("PATH", "none:first:second", 1) == 0);
    SAY("in the second folder: %s", run_by_name("tool", args, environ));
    SAY("with a /: %s", run_by_name("second/tool", args, environ));
    SAY("with a /, not in PATH: %s", run_by_name("./tool", args, environ));
    SAY("in none: %s", run_by_name("toll", args, environ));
    SAY("not executable: %s", run_by_name("marked", args, environ));
    SAY("no name: %s", run_by_name("", args, environ));
    SAY("not there by the PATH of env: %s", run_by_name("child", args, own_path));
    MUST(setenv("PATH", "", 1) == 0);
    SAY("an empty PATH: %s", run_by_name("child", args, environ));
    MUST(setenv("PATH", "first::second", 1) == 0);
    SAY("an empty folder in it: %s", run_by_name("child", args, environ));
    MUST(unsetenv("PATH") == 0);
    SAY("without it: %s", run_by_name("child", args, environ));
    MUST(unlink("first/marked") == 0 && unlink("second/tool") == 0 && rmdir("first") == 0 && rmdir("second") == 0);
}

static void turn_into(void)
{
    const int file = open("out", O_WRONLY | O_CREAT | O_TRUNC, 0644), kept = open("/dev/null", O_RDONLY | O_CLOEXEC);

    MUST(file == 3 && kept == 4);
    SAY("exec: %s", run(CHILD, NULL, (char *[]){ CHILD, "exec", NULL }, environ));
    begin_actions();
    ACTION(adddup2(&actions, file, 1));
    ACTION(adddup2(&actions, kept, 5));
    SAY("exec keeps what is open: %s", run(CHILD, &actions, (char *[]){ CHILD, "exec-say", NULL }, environ));
    SAY("exec keeps what is open: %s", text_of("out"));
    ACTION(destroy(&actions));
    MUST(close(file) == 0 && close(kept) == 0);
}

/* ---- Waiting ---- */

/* One that waits, and has said so. */
static pid_t start_waiting_at(const char *path)
{
    int ends[2];
    char byte;
    pid_t started;

    MUST(pipe2(ends, O_CLOEXEC) == 0);
    begin_actions();
    ACTION(adddup2(&actions, ends[1], 1));
    MUST(posix_spawn(&started, path, &actions, NULL, (char *[]){ "child", "wait", NULL }, environ) == 0);
    ACTION(destroy(&actions));
    MUST(close(ends[1]) == 0 && read(ends[0], &byte, 1) == 1 && close(ends[0]) == 0);
    return started;
}

static pid_t start_waiting(void)
{
    return start_waiting_at(CHILD);
}

/* `kill` comes with 8.3.1.4. */
static void send(pid_t to, int signal)
{
#ifdef ON_LINUX
    MUST(kill(to, signal) == 0);
#else
    MUST((signal == SIGTERM   ? b2h_process_stop(to)
          : signal == SIGKILL ? b2h_process_end(to)
          : signal == SIGTSTP ? b2h_process_pause(to)
                              : b2h_process_continue(to)) == OK);
#endif
}

static pid_t start_exit(char *result)
{
    pid_t started;

    MUST(posix_spawn(&started, CHILD, NULL, NULL, (char *[]){ "child", "exit", result, NULL }, environ) == 0);
    return started;
}

static void waiting(void)
{
    int status = 77, sum = 0;
    struct rusage used;
    siginfo_t info;

    CALL(wait(&status));
    CALL(waitpid(-1, &status, WNOHANG));
    CALL(waitpid(getpid(), &status, 0));
    CALL(waitpid(999999, &status, 0));
    CALL(waitpid(0, &status, 0));
    CALL(waitpid(-999999, &status, 0));
    CALL(waitpid(-1, &status, 0x40));
    SAY("the status stays: %d", status);

    pid_t first = start_exit("1"), second = start_exit("2"), third = start_exit("4");

    SAY("the second: %s", end_of(second));
    SAY("again: %s", end_of(second));
    for (int i = 0; i < 2; i++) {
        const pid_t found = wait(&status);

        MUST(found == first || found == third);
        sum += WEXITSTATUS(status);
    }
    SAY("any: %d", sum);
    first = start_exit("8");
    SAY("by the own group: %d", waitpid(0, &status, 0) == first);
    first = start_exit("9");
    memset(&used, 1, sizeof used);
    SAY("wait4: %d", wait4(first, &status, 0, &used) == first);
    SAY("wait4: %s", status_text(status));
    first = start_exit("9");
    SAY("without a status: %d", waitpid(first, NULL, 0) == first);

    first = start_exit("5");
    CALL(waitid(P_PID, 999999, &info, WEXITED));
    CALL(waitid(P_ALL, 0, &info, 0));
    CALL(waitid(P_PID, (id_t)first, &info, WEXITED));
    SAY("waitid: %d %d %d %d", info.si_signo == SIGCHLD, info.si_pid == first, info.si_code == CLD_EXITED,
        info.si_status);
}

static void changes(void)
{
    int status;
    siginfo_t info;
    pid_t one = start_waiting();

    CALL(waitpid(-1, &status, WNOHANG));
    CALL(waitpid(-1, &status, WNOHANG | WUNTRACED | WCONTINUED));
    CALL(waitpid(0, &status, WNOHANG));
    info.si_pid = 5;
    CALL(waitid(P_ALL, 0, &info, WEXITED | WNOHANG));
    SAY("nothing yet: %d", (int)info.si_pid);
    send(one, SIGTSTP);
    SAY("paused: %d", waitpid(one, &status, WUNTRACED) == one);
    SAY("paused: %s", status_text(status));
    CALL(waitpid(one, &status, WNOHANG | WUNTRACED));
    send(one, SIGCONT);
    SAY("goes on: %d", waitpid(-1, &status, WCONTINUED) == one);
    SAY("goes on: %s", status_text(status));
    send(one, SIGTSTP);
    SAY("by its group: %d", waitpid(0, &status, WUNTRACED) == one);
    send(one, SIGCONT);
    SAY("waitid: %d", waitid(P_PID, (id_t)one, &info, WEXITED | WCONTINUED) == 0 && info.si_code == CLD_CONTINUED);
    send(one, SIGTERM);
    SAY("stopped: %s", end_of(one));

    one = start_waiting();
    send(one, SIGKILL);
    SAY_OURS("by force: signal 15", "by force: %s", end_of(one)); /* until `kill` tells which one it was (8.3.1.4) */
    SAY("crashed: %s", run(CHILD, NULL, (char *[]){ "child", "crash", NULL }, environ));
}

static void groups(void)
{
    int status;

    CALL(setpgid(0, 0));

    const pid_t one = start_waiting();

    SAY("the own group: %d %d", getpgrp() == getpid(), getpgid(0) == getpid());
    CALL(setpgid(0, 999999));
    CALL(setpgid(-3, 0));
    CALL(setpgid(0, -3));
    CALL(setpgid(999999, 0));
    CALL(getpgid(999999));
    CALL(getsid(999999));
    SAY("a child in the same: %d", getpgid(one) == getpgrp());
    SAY_OURS("moved after its exec: 0", "moved after its exec: %d", setpgid(one, 0)); /* Linux: EACCES */
    SAY_OURS("moved after its exec: 1", "moved after its exec: %d", getpgid(one) == one);
    send(one, SIGTERM);
    SAY("its end: %d", waitpid(-getpgid(one), &status, 0) == one);
}

/* ---- Pipes ---- */

static pid_t start_piped(int from, int to, char *const args[])
{
    pid_t started;

    begin_actions();
    ACTION(adddup2(&actions, from, 0));
    ACTION(adddup2(&actions, to, 1));
    MUST(posix_spawn(&started, CHILD, &actions, NULL, args, environ) == 0);
    ACTION(destroy(&actions));
    return started;
}

static void pipes(void)
{
    char *const cat[] = { "child", "cat", NULL };
    int ends[4][2];
    char piece[4096];
    size_t total = 0;
    bool same = true;
    ssize_t got;
    pid_t each[4];

    for (int i = 1; i < 4; i++)
        MUST(pipe2(ends[i], O_CLOEXEC) == 0);
    each[0] = start_piped(0, ends[1][1], (char *[]){ "child", "write", "1000000", NULL });
    each[1] = start_piped(ends[1][0], ends[2][1], cat);
    each[2] = start_piped(ends[2][0], ends[3][1], cat);
    MUST(close(ends[1][0]) == 0 && close(ends[1][1]) == 0 && close(ends[2][0]) == 0 && close(ends[2][1]) == 0 &&
         close(ends[3][1]) == 0);
    while ((got = read(ends[3][0], piece, sizeof piece)) > 0)
        for (ssize_t i = 0; i < got; i++, total++)
            same = same && piece[i] == (char)(total % 1000 % 251);
    MUST(close(ends[3][0]) == 0);
    SAY("through three: %zu bytes, %s", total, same ? "the same" : "others");
    for (int i = 0; i < 3; i++)
        SAY("each: %s", end_of(each[i]));

    /* The last one ends first, as `head`. */
    MUST(pipe2(ends[1], O_CLOEXEC) == 0);
    each[0] = start_piped(0, ends[1][1], (char *[]){ "child", "write", "2000000000", NULL });
    each[1] = start_piped(ends[1][0], 1, (char *[]){ "child", "exit", "0", NULL });
    MUST(close(ends[1][0]) == 0 && close(ends[1][1]) == 0);
    SAY("the last: %s", end_of(each[1]));
    SAY_OURS("the first: signal 15", "the first: %s", end_of(each[0])); /* SIGPIPE comes with 8.3.1.4 */
}

static int compare(void)
{
    compare_begin();
    children_begin();
    MUST(setenv("WORD", "own", 1) == 0);
    groups();
    results();
    file_actions();
    wrong_actions();
    attributes();
    wrong_files();
    scripts();
    by_name();
    turn_into();
    waiting();
    changes();
    pipes();
    MUST(unlink("out") == 0);
    children_end();
    return compare_end();
}

/* ---- Only ours ---- */

#ifndef ON_LINUX

static int64_t now(void)
{
    int64_t us;

    MUST(b2h_clock_uptime(&us) == OK);
    return us;
}

static int text_program(void)
{
    char *const args[] = { "x", "say", NULL };

    /* Linux's posix_spawnp doesn't give it to the shell, as its execvp does. Ours has none yet, or the tests' one. */
    make_text("/tmp/text", "exit 3\n", 0755);
    MUST(setenv("PATH", "/tmp", 1) == 0);

    pid_t started;
    const int error = posix_spawnp(&started, "text", NULL, NULL, args, environ);

    if (access("/bin/sh", X_OK) < 0)
        MUST(error == ENOENT);
    else
        MUST(error == 0 && strcmp(end_of(started), "result 2") == 0); /* the small one can't do files */
    MUST(posix_spawn(&started, "/tmp/text", NULL, NULL, args, environ) == ENOEXEC && unlink("/tmp/text") == 0);

    make_text("/tmp/text", "#!/usr/bin/env none\n", 0755);
    MUST(posix_spawn(&started, "/tmp/text", NULL, NULL, args, environ) == ENOENT); /* Linux: `env` ends with 127 */
    MUST(unlink("/tmp/text") == 0);

    /* The folder to go back to is gone. */
    posix_spawn_file_actions_t to_root;

    MUST(mkdir("/tmp/gone", 0755) == 0 && chdir("/tmp/gone") == 0 && rmdir("/tmp/gone") == 0);
    MUST(posix_spawn_file_actions_init(&to_root) == 0 && posix_spawn_file_actions_addchdir_np(&to_root, "/") == 0);
    MUST(posix_spawn(&started, ITSELF, &to_root, NULL, args, environ) == ENOENT && chdir("/") == 0);
    return 0;
}

/* Several threads start programs at once, each with a file of its own as the output. */
static void start_many(void *data)
{
    bool *good = data;
    char path[40];
    posix_spawn_file_actions_t mine;
    char *const args[] = { "child", "say", path, NULL };

    snprintf(path, sizeof path, "/tmp/out-%p", data);
    for (int i = 0; i < 5; i++) {
        pid_t started;
        int status;
        FILE *file;
        char line[100] = "";

        if (posix_spawn_file_actions_init(&mine) != 0 ||
            posix_spawn_file_actions_addopen(&mine, 1, path, O_WRONLY | O_CREAT | O_TRUNC, 0644) != 0 ||
            posix_spawn(&started, ITSELF, &mine, NULL, args, environ) != 0 ||
            waitpid(started, &status, 0) != started || status != 0)
            return;
        posix_spawn_file_actions_destroy(&mine);
        file = fopen(path, "r");
        if (!file || !fgets(line, sizeof line, file) || !strstr(line, path) || fclose(file) != 0)
            return;
    }
    *good = unlink(path) == 0;
}

static int threads(void)
{
    static bool good[3];
    int each[3];

    for (int i = 0; i < 3; i++)
        MUST(b2h_thread_start(start_many, &good[i], &each[i]) == OK);
    for (int i = 0; i < 3; i++)
        MUST(b2h_thread_wait(each[i], FOREVER) == OK && good[i]);
    MUST(fcntl(3, F_GETFD) == -1);
    return 0;
}

/* ---- The list of the terminal ---- */

static int list_size(const char *terminal, int also)
{
    Database *settings;
    char path[100], key[30];
    int64_t value;
    int size = 0;
    bool found = false;

    snprintf(path, sizeof path, "%s/settings", terminal);
    MUST(res2h_db_open(path, OPEN_READ, &settings, NULL, 0) == OK);
    for (;; size++) {
        snprintf(key, sizeof key, "foreground/%d", size);
        if (res2h_db_get_int(settings, key, &value) != OK)
            break;
        found = found || value == also;
    }
    MUST(res2h_db_close(settings) == OK && (!also || found));
    return size;
}

/* The list is from now on this number, so many times. */
static void fill_list(const char *terminal, int number, int times)
{
    Database *settings;
    char path[100];

    snprintf(path, sizeof path, "%s/settings", terminal);
    MUST(res2h_db_open(path, OPEN_WRITE, &settings, NULL, 0) == OK);
    MUST(res2h_db_set_empty(settings, "foreground", DB_LIST) == OK);
    for (int i = 0; i < times; i++)
        MUST(res2h_db_set_int(settings, "foreground/-", number) == OK);
    MUST(res2h_db_close(settings) == OK);
}

static void type_ctrl_c(const char *terminal)
{
    Stream *keys;
    char path[100];

    snprintf(path, sizeof path, "%s/input", terminal);
    MUST(res2h_stream_open(path, OPEN_WRITE, &keys, 0) == OK);
    MUST(res2h_stream_write(keys, "\003", 1, NULL, 0) == OK && res2h_stream_close(keys) == OK);
}

/* A shell's part: it isn't in the list itself. The middle one starts the last, and waits for it. */
static int terminal(void)
{
    static char folder[100];
    int ends[2], status;
    char byte;
    pid_t middle, last;
    posix_spawnattr_t new_group;
    char *const wait_args[] = { "child", "wait", NULL }, *const exit_args[] = { "child", "exit", "3", NULL };

    MUST(b2h_pty_create(80, 25, folder, sizeof folder) == OK && setenv("TERMINAL", folder, 1) == 0);

    /* Not in the list: nobody is added. */
    last = start_waiting_at(ITSELF);
    MUST(list_size(folder, 0) == 0 && b2h_process_stop(last) == OK && strcmp(end_of(last), "signal 15") == 0);

    /* The middle one waits until it is in the list, and then starts the other. */
    MUST(pipe2(ends, O_CLOEXEC) == 0);
    begin_actions();
    ACTION(adddup2(&actions, ends[1], 1));
    MUST(posix_spawn(&middle, ITSELF, &actions, NULL, (char *[]){ "child", "middle", NULL }, environ) == 0);
    ACTION(destroy(&actions));
    MUST(close(ends[1]) == 0);
    fill_list(folder, middle, 1);
    MUST(read(ends[0], &byte, 1) == 1); /* from the last one */
    while (list_size(folder, 0) != 2)
        usleep(5000);
    type_ctrl_c(folder);
    MUST(read(ends[0], &byte, 1) == 0 && close(ends[0]) == 0); /* both have ended */
    MUST(waitpid(middle, &status, 0) == middle && WIFSIGNALED(status));

    /* This program in it: the child is in the list until its end was told, and was stopped by Ctrl-C. */
    fill_list(folder, getpid(), 1);
    last = start_waiting_at(ITSELF);
    MUST(list_size(folder, last) == 2);
    MUST(b2h_process_stop(last) == OK && strcmp(end_of(last), "signal 2") == 0 && list_size(folder, getpid()) == 1);

    MUST(posix_spawnattr_init(&new_group) == 0);
    MUST(posix_spawnattr_setflags(&new_group, POSIX_SPAWN_SETPGROUP) == 0);
    MUST(posix_spawn(&last, ITSELF, NULL, &new_group, wait_args, environ) == 0 && list_size(folder, 0) == 1);
    MUST(b2h_process_stop(last) == OK && strcmp(end_of(last), "signal 15") == 0);

    /* One that is moved to another group leaves it. */
    last = start_waiting_at(ITSELF);
    MUST(list_size(folder, last) == 2 && setpgid(last, last) == 0 && list_size(folder, 0) == 1);
    MUST(b2h_process_stop(last) == OK && strcmp(end_of(last), "signal 15") == 0);

    /* No room: it runs all the same. */
    fill_list(folder, getpid(), 16);
    MUST(posix_spawn(&last, ITSELF, NULL, NULL, exit_args, environ) == 0);
    MUST(strcmp(end_of(last), "result 3") == 0 && list_size(folder, getpid()) == 16);

    /* A terminal that is gone. */
    fill_list(folder, getpid(), 1);
    last = start_waiting_at(ITSELF);
    MUST(res2h_remove(folder) == OK && b2h_process_stop(last) == OK && strcmp(end_of(last), "signal 2") == 0);
    return 0;
}

/* Once it is in the list of the terminal, which the one that started it does. */
static int child_between(void)
{
    const char *folder = getenv("TERMINAL");
    pid_t started;

    while (list_size(folder, 0) == 0)
        usleep(5000);
    MUST(posix_spawn(&started, ITSELF, NULL, NULL, (char *[]){ "child", "wait", NULL }, environ) == 0);
    waitpid(started, NULL, 0);
    return 0;
}

/* For test/kernel/posix.c: TIMES programs that end at once. */
#define TIMES 10

static int measure(char what)
{
    const char *args[] = { "child", "exit", "0", NULL };
    const int64_t start = now();

    for (int i = 0; i < TIMES; i++) {
        pid_t started;
        int status = 0;

        if (what == 'P') {
            MUST(posix_spawn(&started, ITSELF, NULL, NULL, (char *const *)args, environ) == 0);
            MUST(waitpid(started, &status, 0) == started && status == 0);
        } else {
            MUST(b2h_process_start(ITSELF, args, NULL, NULL, NULL, &started) == OK);
            MUST(b2h_process_wait(started, NULL, FOREVER) == OK);
        }
    }

    char line[100];

    snprintf(line, sizeof line, "%s: %d us for each", what == 'P' ? "posix_spawn with waitpid" :
             "b2h_process_start with b2h_process_wait", (int)((now() - start) / TIMES));
    b2h_log(line);
    return 0;
}

static int only_ours(const char *letter)
{
    MUST(chmod(ITSELF, 0755) == 0);
    switch (*letter) {
    case 'x': return text_program();
    case 't': return threads();
    case 'f': return terminal();
    case 'P':
    case 'B': return measure(*letter);
    }
    return 1;
}

#endif

int main(int count, char **args)
{
    if (count > 1 && args[1][0] && args[1][1])
        return child(count, args);
#ifndef ON_LINUX
    if (count > 1 && args[1][0])
        return only_ours(args[1]);
#endif
    return compare();
}
