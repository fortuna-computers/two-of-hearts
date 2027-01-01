/* Kshell in the emulator, through a pipe and through a terminal. The computer that it runs in is
 * this program again, with TEST_CASE: a kernel thread logs all the time, and so does a program. */
#include "computer.h"
#include "kernel.h"
#include "kshell.h"
#include "log.h"
#include "module.h"
#include "pc.h"
#include "process.h"
#include "resolver.h"

/* ---- The computer ---- */

static void log_ticks(void *arg)
{
    (void)arg;
    for (int i = 0;; i++) {
        log_info("test", "tick %d", i);
        thread_sleep(5);
    }
}

static void on_end(int number, const ProcessEnd *end, void *arg)
{
    (void)arg;
    log_info("test", "program %d ended, reason %d", number, end->reason);
}

static void run_computer(void)
{
    static char rom[512];
    size_t size;
    int number;

    snprintf(rom, sizeof rom, "%s/test/kernel/rom.img", getenv("BUILD"));
    rom_image_open(rom);
    kshell_ask(); /* before kshell_init: it opens as soon as it can */
    resolver_init();
    modules_init();
    void *file = program_file("log-count", &size);
    CHECK(process_start_file("log-count", file, size, NULL, on_end, NULL, &number) == CODE_OK);
    mem_free(file);
    CHECK(thread_create("ticks", log_ticks, NULL, 4096, PRIORITY_NORMAL) != NULL);
    kshell_init();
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
    CHECK(shown_colors[seen - 2] == 92); /* the prompt is green */

    type("help\n");
    EXPECT("lists the commands, or explains one");
    EXPECT("q quit"); /* it has a row more than fits */
    type("\033[F"); /* End */
    EXPECT("leaves kshell, and the programs go on");
    type("q");
    EXPECT("kshell> ");
    type("nonsense\n");
    EXPECT("nonsense: no such command; help lists them\n");
    type("re\t\t\t"); /* one candidate, and then no arguments to complete */
    EXPECT("restart ");
    type("\x15" "lo\tx\n");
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

    /* The lines from meanwhile, once. The program's own end a little after the first ones, when
     * kshell has asked for the terminal's size: 60 ticks at most. */
    for (int i = 0; i < 100; i++)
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

static void test_folders(void)
{
    start_with_pipes();
    EXPECT("kshell> ");
    type("cd /\t"); /* one Tab adds nothing, a second lists */
    EXPECT("kshell> cd /");
    type("\t");
    EXPECT("/bin  /dev/  /home  /lib  /net/  /proc/  /rom/  /settings/  /shared/  /tmp/  \n");
    EXPECT("kshell> cd /");
    type("t\t");
    EXPECT("kshell> cd /tmp/");
    type("\n");
    EXPECT("kshell /tmp> ");
    type("ls\n");
    EXPECT("nothing here\n");
    EXPECT("kshell /tmp> ");
    type("exit\n");
    EXPECT("test: tick ");
    kill(computer, SIGQUIT);
    EXPECT("Nothing looks wrong.\n");
    EXPECT("kshell /tmp> "); /* it stayed */
    type("cd\n");
    EXPECT("kshell> ");
    kill(computer, SIGTERM);
    check_end();
    close_pipes();
}

/* Up to a key, which isn't in the next line. */
static void check_run_until(const char *before, const char *key)
{
    char command[32];

    snprintf(command, sizeof command, "run\n%s", before); /* typed before it runs: they don't count */
    type(command);
    EXPECT("The programs are running. A key pauses them.");
    thread_sleep(300);
    CHECK(!read_more(0) || strstr(text + seen, "ran for") == NULL);
    type(key);
    EXPECT("The programs ran for ");
    size_t time = seen;
    EXPECT(" s.\n");
    unsigned seconds = 9, ms = 0;
    CHECK(sscanf(text + time, "%u.%3u s.\n", &seconds, &ms) == 2 && seconds * 1000 + ms >= 250);
    EXPECT("kshell> ");
    type("help heap\n");
    EXPECT("kshell> help heap\nusage: heap\n");
    EXPECT("kshell> ");
}

static void test_run(void)
{
    start_with_pipes();
    EXPECT("kshell> ");
    check_run_until("", "x");
    check_run_until("", "\x04"); /* Ctrl-D: kshell stays open */
    check_run_until("", "\n");
    check_run_until("abc", "\033[A"); /* Up */
    type("run 60000\n"); /* a key pauses before the time is over */
    EXPECT("A key pauses them.");
    thread_sleep(100);
    type("q");
    EXPECT("The programs ran for ");
    EXPECT("kshell> ");
    type("exit\n");
    EXPECT("log-count: count ");
    kill(computer, SIGINT);
    check_end();
    close_pipes();
}

static void test_restart(void)
{
    start_with_pipes();
    EXPECT("kshell> ");
    type("restart\n");
    EXPECT("program 1 ended, reason 2\n"); /* PROCESS_STOPPED, although it was paused */
    EXPECT("kernel: restarting\n");
    EXPECT("kshell> ");
    type("exit\n");
    EXPECT("test: tick "); /* any: on a busy PC many came before kshell opened */
    kill(computer, SIGTERM);
    check_end();
    close_pipes();
}

static void test_off(void)
{
    start_with_pipes();
    EXPECT("kshell> ");
    type("off now\n");
    EXPECT("usage: off\n");
    type("off\n");
    EXPECT("program 1 ended, reason 2\n");
    EXPECT("kernel: off: the power can be turned off now\n");
    check_end();
    close_pipes();
}

static void test_terminal(void)
{
    start_with_terminal();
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
    close_terminal();
}

void kernel_main(void)
{
    if (getenv("TEST_CASE")) {
        run_computer();
        return;
    }
    test_pipes();
    test_folders();
    test_run();
    test_restart();
    test_off();
    test_terminal();
    test_end();
}
