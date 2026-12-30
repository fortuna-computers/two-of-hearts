/* console_read, with a pipe and with a terminal in the place of standard input. The terminal
 * needs a process of its own, in a new session: this program runs itself again, with TEST_CASE. */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#include "kernel.h"
#include "pc.h"
#include "test.h"

/* ---- A pipe ---- */

static void test_pipe(void)
{
    int ends[2];
    char buf[8] = "";

    CHECK(pipe2(ends, O_CLOEXEC) == 0);
    dup2(ends[0], STDIN_FILENO);
    CHECK(console_read(buf, sizeof buf) == 0);

    CHECK(write(ends[1], "abc", 3) == 3);
    CHECK(console_read(buf, sizeof buf) == 3);
    CHECK(memcmp(buf, "abc", 3) == 0);
    CHECK(console_read(buf, sizeof buf) == 0);

    CHECK(write(ends[1], "0123456789", 10) == 10);
    CHECK(console_read(buf, sizeof buf) == 8);
    CHECK(memcmp(buf, "01234567", 8) == 0);
    CHECK(console_read(buf, sizeof buf) == 2);
    CHECK(memcmp(buf, "89", 2) == 0);

    close(ends[1]);
    CHECK(console_read(buf, sizeof buf) == 0);
    CHECK(console_read(buf, sizeof buf) == 0);

    close(STDIN_FILENO);
    CHECK(console_read(buf, sizeof buf) == 0);
    close(ends[0]);
}

/* ---- A terminal: the program that uses it ---- */

static void read_key(void)
{
    char key = 0;

    console_read(&key, 0); /* changes the terminal */
    console_write("ready\n", 6);
    while (console_read(&key, 1) == 0)
        thread_sleep(5);
    if (key != 'k')
        console_write("wrong key\n", 10);
}

static _Noreturn void run_case(const char *name)
{
    read_key();
    if (strcmp(name, "crash") == 0)
        kernel_crash("on purpose");
    if (strcmp(name, "fault") == 0)
        *(int *volatile)NULL = 1;
    if (strcmp(name, "restart") == 0) {
        setenv("TEST_CASE", "exit", 1);
        platform_restart(false);
    }
    if (strcmp(name, "stop") == 0) {
        kill(getpid(), SIGINT);
        thread_sleep(FOREVER);
    }
    exit(0);
}

/* ---- The terminal's other side ---- */

static bool in_line_mode(int terminal)
{
    struct termios now;

    CHECK(tcgetattr(terminal, &now) == 0);
    return (now.c_lflag & (ICANON | ECHO)) == (ICANON | ECHO);
}

/* Reads what the program writes until this text comes. */
static bool wait_for_text(int master, const char *text)
{
    char all[4096] = "";
    size_t size = 0;
    struct pollfd input = { .fd = master, .events = POLLIN };

    while (size < sizeof all - 1 && poll(&input, 1, 10000) > 0) {
        ssize_t n = read(master, all + size, sizeof all - 1 - size);
        if (n <= 0)
            break;
        size += (size_t)n;
        all[size] = '\0';
        if (strstr(all, text))
            return true;
    }
    test_print(all);
    return false;
}

/* Until the program ends, since a full terminal would stop it. */
static int wait_for_end(int master, pid_t child)
{
    struct pollfd input = { .fd = master, .events = POLLIN };
    char buf[1024];
    int status;

    while (waitpid(child, &status, WNOHANG) == 0)
        if (poll(&input, 1, 10) > 0 && read(master, buf, sizeof buf) < 0 && errno != EIO)
            break;
    return status;
}

static void test_terminal(const char *name, int times, int expected_signal)
{
    int master = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
    char path[64];

    CHECK(master >= 0 && grantpt(master) == 0 && unlockpt(master) == 0);
    CHECK(ptsname_r(master, path, sizeof path) == 0);
    int terminal = open(path, O_RDWR | O_NOCTTY | O_CLOEXEC); /* or its mode is lost at the end */
    CHECK(in_line_mode(terminal));

    pid_t child = fork();
    if (child == 0) {
        sigset_t none;
        char home[512];

        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        setsid();
        ioctl(terminal, TIOCSCTTY, 0);
        dup2(terminal, STDIN_FILENO);
        dup2(terminal, STDOUT_FILENO);
        dup2(terminal, STDERR_FILENO);
        setenv("TEST_CASE", name, 1);
        setrlimit(RLIMIT_CORE, &(struct rlimit){ 0 });
        /* The emulator's folder has only one user, and this process has it. */
        snprintf(home, sizeof home, "%s/console", getenv("HOME"));
        mkdir(home, 0700);
        setenv("HOME", home, 1);
        execl("/proc/self/exe", "console", (char *)NULL);
        _exit(1);
    }
    for (int i = 0; i < times; i++) {
        CHECK(wait_for_text(master, "ready"));
        CHECK(!in_line_mode(terminal));
        CHECK(write(master, "k", 1) == 1);
    }
    if (expected_signal) { /* kshell opens after a crash, until Ctrl-C */
        CHECK(wait_for_text(master, "kshell> "));
        CHECK(write(master, "\x03", 1) == 1);
    }

    int status = wait_for_end(master, child);
    if (expected_signal)
        CHECK(WIFSIGNALED(status) && WTERMSIG(status) == expected_signal);
    else
        CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    CHECK(in_line_mode(terminal));
    close(terminal);
    close(master);
}

void kernel_main(void)
{
    const char *name = getenv("TEST_CASE");

    if (name)
        run_case(name);
    test_terminal("exit", 1, 0);
    test_terminal("stop", 1, 0);
    test_terminal("restart", 2, 0);
    test_terminal("crash", 1, SIGABRT);
    test_terminal("fault", 1, SIGABRT);
    test_pipe();
    test_end();
}
