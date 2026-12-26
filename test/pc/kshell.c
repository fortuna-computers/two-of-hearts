/* Kshell in the emulator, through a pipe and through a terminal. The computer that it runs in is
 * this program again, with TEST_CASE: a kernel thread logs all the time, and so does a program. */
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#include "kernel.h"
#include "kshell.h"
#include "log.h"
#include "program.h"
#include "test.h"

/* ---- The computer ---- */

static void log_ticks(void *arg)
{
    (void)arg;
    for (int i = 0;; i++) {
        log_info("test", "tick %d", i);
        thread_sleep(5);
    }
}

static void on_end(int number, const ProgramEnd *end, void *arg)
{
    (void)arg;
    log_info("test", "program %d ended, reason %d", number, end->reason);
}

static void run_computer(void)
{
    size_t size;
    int number;

    kshell_ask(); /* before kshell_init: it opens as soon as it can */
    programs_init();
    void *file = program_file("log-count", &size);
    CHECK(program_start("log-count", file, size, on_end, NULL, &number) == CODE_OK);
    mem_free(file);
    CHECK(thread_create("ticks", log_ticks, NULL, 4096, PRIORITY_NORMAL) != NULL);
    kshell_init();
}

/* ---- Its user ---- */

static pid_t computer;
static int to_computer, from_computer;
static const char *size_answer; /* what the terminal says when it is asked for its size */

/* All that it wrote, without the terminal's codes. */
static char text[4 * 1024 * 1024];
static size_t text_size;
static size_t seen; /* up to here expect has looked */

static void start_computer(int in, int out)
{
    static int count;
    char home[512];

    snprintf(home, sizeof home, "%s/computer%d", getenv("HOME"), count++);
    text_size = seen = 0;
    text[0] = '\0';
    size_answer = NULL;
    computer = fork();
    if (computer == 0) {
        sigset_t none;

        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        setsid();
        if (isatty(in))
            ioctl(in, TIOCSCTTY, 0);
        dup2(in, STDIN_FILENO);
        dup2(out, STDOUT_FILENO);
        dup2(out, STDERR_FILENO);
        /* The emulator's folder has only one user, and this process has it. */
        mkdir(home, 0700);
        setenv("HOME", home, 1);
        setenv("TEST_CASE", "computer", 1);
        execl("/proc/self/exe", "kshell", (char *)NULL);
        _exit(1);
    }
}

static void type(const char *keys)
{
    CHECK(write(to_computer, keys, strlen(keys)) == (ssize_t)strlen(keys));
}

static void add_without_codes(const char *bytes, ssize_t count)
{
    static enum { TEXT, ESCAPE, CODE } state;

    for (ssize_t i = 0; i < count; i++) {
        char c = bytes[i];

        if (c == '\033') {
            state = ESCAPE;
        } else if (state == ESCAPE) {
            state = c == '[' ? CODE : TEXT;
        } else if (state == CODE) {
            if (isalpha((unsigned char)c)) {
                state = TEXT;
                if (c == 'n' && size_answer)
                    type(size_answer);
            }
        } else if (c != '\r' && text_size < sizeof text - 1) {
            text[text_size++] = c;
        }
    }
    text[text_size] = '\0';
}

/* False at the end, or after this time without anything. */
static bool read_more(int ms)
{
    struct pollfd input = { .fd = from_computer, .events = POLLIN };
    char bytes[4096];

    if (poll(&input, 1, ms) <= 0)
        return false;
    ssize_t count = read(from_computer, bytes, sizeof bytes);
    if (count <= 0)
        return false;
    add_without_codes(bytes, count);
    return true;
}

static void check_expect(const char *wanted, int line)
{
    uint64_t start = time_now_us();
    char *found;

    while (!(found = strstr(text + seen, wanted)))
        if (time_now_us() - start > 10000000 || !read_more(10000)) {
            test_check(false, __FILE__, line, wanted);
            test_print(text + (text_size > 2000 ? text_size - 2000 : 0));
            kill(computer, SIGKILL);
            test_end();
        }
    seen = (size_t)(found - text) + strlen(wanted);
}

#define EXPECT(wanted) check_expect(wanted, __LINE__)

/* Reads until it ends, and checks that it ended cleanly. */
static void check_end(void)
{
    int status;

    while (waitpid(computer, &status, WNOHANG) == 0)
        read_more(10);
    while (read_more(0))
        ;
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    EXPECT("kernel: stopped\n");
}

static void start_with_pipes(void)
{
    int in[2], out[2];

    CHECK(pipe2(in, O_CLOEXEC) == 0 && pipe2(out, O_CLOEXEC) == 0);
    to_computer = in[1];
    from_computer = out[0];
    start_computer(in[0], out[1]);
    close(in[0]);
    close(out[1]);
}

static void close_pipes(void)
{
    close(to_computer);
    close(from_computer);
}

/* ---- What was logged ---- */

/* In this part of the text, the lines "tick N" must follow one another from *next on. Returns the
 * most of them without a line of the program in between. */
static int check_ticks(size_t from, size_t to, int *next)
{
    int row = 0, longest = 0, wrong = 0;

    for (char *line = text + from; line < text + to; line = strchr(line, '\n') + 1) {
        int number;

        /* sscanf would skip an empty line */
        if (isdigit((unsigned char)*line) &&
            sscanf(line, "%*u.%*3u test: tick %d\n", &number) == 1) {
            if (number != *next)
                wrong++;
            *next = number + 1;
            row++;
        } else if (strstr(line, "log-count: count ") &&
                   strstr(line, "log-count: count ") < strchr(line, '\n')) {
            row = 0;
        }
        if (row > longest)
            longest = row;
        if (!strchr(line, '\n'))
            break;
    }
    CHECK(wrong == 0);
    return longest;
}

/* ---- The tests ---- */

static void test_pipes(void)
{
    int next = 0;

    start_with_pipes();
    EXPECT(" since the start\n"); /* it was asked for before the start */
    EXPECT("Nothing looks wrong.\n");
    EXPECT("kshell> ");
    type("exit\n");
    EXPECT("tick 20\n");
    EXPECT("\n");
    kill(computer, SIGQUIT);
    EXPECT(" since the start\n");
    size_t open = seen;
    EXPECT("kshell> ");

    type("help\n");
    EXPECT("lists the commands, or explains one\n");
    EXPECT("leaves kshell, and the programs go on\n");
    EXPECT("kshell> ");
    type("nonsense\n");
    EXPECT("nonsense: no such command; help lists them\n");
    type("re\t\t\t"); /* one candidate, and then no arguments to complete */
    EXPECT("restart ");
    type("\x15" "l\tx\n");
    EXPECT("usage: log\n");

    kill(computer, SIGQUIT); /* it is already open */
    thread_sleep(200);
    type("log\n");
    EXPECT("q quit");
    type("/tick 3\n");
    EXPECT("tick 3");
    type("q");
    EXPECT("kshell> ");
    type("exit\n");
    EXPECT("exit\n\n"); /* the end of the line, and the one before the missed lines */
    size_t closed = seen;
    CHECK(strstr(text + open, "since the start") == NULL);

    /* The lines from meanwhile, once, and only the kernel's. */
    for (int i = 0; i < 50; i++)
        EXPECT("test: tick ");
    EXPECT("log-count: count ");
    EXPECT("\n");
    char *first = strstr(text, "test: tick 0\n");
    CHECK(first != NULL);
    while (first && first > text && first[-1] != '\n')
        first--;
    check_ticks((size_t)(first - text), open, &next);
    CHECK(next > 20);
    CHECK(check_ticks(closed, seen, &next) >= 20);

    /* The history survives. Ctrl-D closes too. */
    kill(computer, SIGQUIT);
    EXPECT("kshell> ");
    type("help log\n");
    EXPECT("shows the kernel's log\n");
    EXPECT("kshell> ");
    type("\x04");
    EXPECT("log-count: count ");
    CHECK(strstr(text + closed, "lines were lost") == NULL);
    kill(computer, SIGQUIT);
    EXPECT("kshell> ");
    type("\033[A\n");
    EXPECT("shows the kernel's log\n");
    EXPECT("kshell> ");

    kill(computer, SIGINT);
    check_end();
    close_pipes();
}

static void test_restart(void)
{
    start_with_pipes();
    EXPECT("kshell> ");
    type("restart\n");
    EXPECT("program 1 ended, reason 2\n"); /* PROGRAM_STOPPED, although it was paused */
    EXPECT("kernel: restarting\n");
    EXPECT("kshell> ");
    type("exit\n");
    EXPECT("test: tick 5\n");
    kill(computer, SIGTERM);
    check_end();
    close_pipes();
}

static void test_terminal(void)
{
    int master = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
    char path[64];
    struct termios before, after;

    CHECK(master >= 0 && grantpt(master) == 0 && unlockpt(master) == 0);
    CHECK(ptsname_r(master, path, sizeof path) == 0);
    int terminal = open(path, O_RDWR | O_NOCTTY | O_CLOEXEC); /* or its mode is lost at the end */
    CHECK(tcgetattr(terminal, &before) == 0);
    to_computer = from_computer = master;
    start_computer(terminal, terminal);
    size_answer = "he\033[10;60Rlp exit\n"; /* the user is typing meanwhile */

    EXPECT("kshell> ");
    EXPECT("leaves kshell, and the programs go on\n");
    EXPECT("kshell> ");
    size_answer = "\033[10;60R";
    type("exit\n");
    EXPECT("tick 30\n");
    type("\x1c"); /* Ctrl-\ */
    EXPECT("kshell> ");
    type("log\n");
    EXPECT(" of "); /* it opens at the end */
    const char *range = text + seen;
    while (*range != '-')
        range--;
    int last = 0, total = -1;
    CHECK(sscanf(range, "-%d of %d", &last, &total) == 2 && last == total);
    EXPECT("arrows");
    type("\033[H");
    EXPECT("1-9 of "); /* the terminal has 10 rows */
    type("\033");
    EXPECT("kshell> ");

    type("\x03"); /* Ctrl-C */
    check_end();
    CHECK(tcgetattr(terminal, &after) == 0);
    CHECK(after.c_lflag == before.c_lflag);
    close(terminal);
    close(master);
}

void kernel_main(void)
{
    if (getenv("TEST_CASE")) {
        run_computer();
        return;
    }
    test_pipes();
    test_restart();
    test_terminal();
    test_end();
}
