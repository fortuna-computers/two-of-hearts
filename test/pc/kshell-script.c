/* Commands that a script gives to kshell over the link: the exact bytes of the answers. The
 * computer is this program again, as in kshell.c. */
#include <inttypes.h>
#include <pthread.h>

#include "computer.h"
#include "driver.h"
#include "internal.h"
#include "kernel.h"
#include "kshell.h"
#include "link-user.h"
#include "log.h"
#include "platform_limits.h"
#include "process.h"

#define LINES 300 /* of the log: more than a page */

/* ---- The computer ---- */

static void run_computer(void)
{
    static char block[65536];

    processes_init();
    drivers_start(platform_drivers);
    kshell_init();
    memset(block, 'x', sizeof block);
    for (int i = 0; i < LINES; i++)
        log_info("test", "line %d", i);
    log_info("test", "block at %" PRIxPTR " ready", (uintptr_t)block);
}

/* ---- The script ---- */

/* What the computer also writes to its standard output, or it would wait when the pipe is full. */
static void *empty_pipe(void *arg)
{
    char bytes[4096];

    while (read(*(int *)arg, bytes, sizeof bytes) > 0)
        ;
    return NULL;
}

static char raw[1024 * 1024]; /* what came since the last command was sent */
static size_t raw_size;

/* Sends it, and returns what is between the marks, after the command's line. shown is that line. */
static char *ask_shown(const char *command, const char *shown, int line)
{
    static const char before[] = "\r\n\002";
    uint64_t start = time_now_us();
    char *begin = NULL, *end = NULL;

    raw_size = 0;
    raw[0] = '\0';
    type("\001");
    type(command);
    type("\r");
    while (!end && time_now_us() - start < SOON_US) {
        struct pollfd input = { .fd = from_computer, .events = POLLIN };

        if (poll(&input, 1, 100) <= 0)
            continue;
        ssize_t count = read(from_computer, raw + raw_size, sizeof raw - 1 - raw_size);
        if (count <= 0)
            break;
        add_without_codes(raw + raw_size, count); /* for EXPECT */
        raw_size += (size_t)count;
        raw[raw_size] = '\0';
        begin = strstr(raw, before);
        end = begin ? strstr(begin, "\003\n") : NULL;
    }
    test_check(end != NULL, __FILE__, line, "an answer");
    if (!end)
        test_end();
    *end = '\0';
    begin += sizeof before - 1;
    size_t size = strlen(shown);
    test_check(strncmp(begin, shown, size) == 0 && begin[size] == '\n', __FILE__, line,
               "the command comes back");
    for (char *c = begin; *c; c++)
        if ((unsigned char)*c < ' ' && *c != '\n') {
            test_check(false, __FILE__, line, "only text and ends of line");
            break;
        }
    test_check(end[-1] == '\n', __FILE__, line, "the last line ends");
    return begin + size + 1;
}

#define ASK(command) ask_shown(command, command, __LINE__)

static void test_answers(void)
{
    char command[64], line[32];
    char *answer;

    CHECK(strcmp(ASK(""), "") == 0);
    CHECK(strstr(ASK("help log"), "shows the kernel's log\n") != NULL);
    CHECK(strstr(ASK("show"), "\nsound ") != NULL);
    CHECK(strcmp(ASK("nonsense"), "nonsense: no such command; help lists them\n") == 0);
    CHECK(strchr(ASK("help \"log"), '\n') != NULL);

    /* Longer than a page of 24 rows. */
    answer = ASK("log");
    for (int i = 0; i < LINES; i++) {
        snprintf(line, sizeof line, "test: line %d\n", i);
        CHECK(strstr(answer, line) != NULL);
    }
    const char *block = strstr(answer, "block at ");
    uintptr_t address = 0;
    CHECK(block && sscanf(block, "block at %" SCNxPTR, &address) == 1);

    /* Longer than kshell keeps. */
    snprintf(command, sizeof command, "ram %" PRIxPTR " 65536", address);
    answer = ASK(command);
    char last[64];
    snprintf(last, sizeof last, "(the rest didn't fit in %d KB)\n", KSHELL_OUTPUT_SIZE / 1024);
    CHECK(strlen(answer) > KSHELL_OUTPUT_SIZE - 16 * 1024);
    CHECK(strcmp(answer + strlen(answer) - strlen(last), last) == 0);
}

static void test_too_long(void)
{
    char command[301], kept[LINE_BYTES + 1];

    memset(command, 'y', sizeof command - 1);
    command[sizeof command - 1] = '\0';
    memcpy(kept, command, LINE_BYTES);
    kept[LINE_BYTES] = '\0';
    CHECK(strstr(ask_shown(command, kept, __LINE__), "no such command") != NULL);
}

/* What a person does at the same time isn't touched. */
static void test_person(void)
{
    type("help heap\r");
    EXPECT("kshell> help heap\n");
    EXPECT("kshell> ");
    type("abc\033[D"); /* Left */
    EXPECT("kshell> abc");
    ASK("help log");
    EXPECT("\003\nkshell> abc");
    type("X");
    EXPECT("kshell> abXc");
    type("\033[A"); /* Up: not the script's */
    EXPECT("kshell> help heap");
    type("\033[B");
    EXPECT("kshell> abXc");
    type("\025");

    /* Ctrl-A alone: a second later the keys count again. The first ones are lost. */
    type("\001");
    thread_sleep(1500);
    type("def");
    EXPECT("kshell> def");
    type("\025");
}

static void test_less(void)
{
    type("log\r");
    EXPECT("q quit");
    type("\001show\r"); /* only leaves */
    EXPECT("kshell> ");
    CHECK(strcmp(ASK(""), "") == 0);
    type("log\r");
    EXPECT("q quit");
    type("/abc");
    EXPECT("/abc");
    type("\001\r");
    EXPECT("kshell> ");
    CHECK(strcmp(ASK(""), "") == 0);
    CHECK(strstr(text, "\002show\nshow") == NULL);
}

static void test_close(void)
{
    CHECK(strcmp(ASK("exit"), "") == 0);
    while (!strstr(text + seen, " since the start\n")) { /* it may still be closing */
        kill(computer, SIGQUIT);
        read_more(100);
    }
    EXPECT("kshell> ");
}

void kernel_main(void)
{
    char folder[512];
    pthread_t reader;

    if (getenv("TEST_CASE")) {
        run_computer();
        return;
    }
    start_with_pipes();
    EXPECT(" ready\n");
    int input = to_computer, output = from_computer;
    snprintf(folder, sizeof folder, "%s/computer0/.two-of-hearts", getenv("HOME"));
    to_computer = from_computer = connect_to(folder);
    CHECK(pthread_create(&reader, NULL, empty_pipe, &output) == 0);
    kill(computer, SIGQUIT);
    EXPECT("kshell> ");

    test_answers();
    test_too_long();
    test_person();
    test_less();
    test_close();

    kill(computer, SIGINT);
    check_end();
    CHECK(pthread_join(reader, NULL) == 0);
    close(to_computer);
    to_computer = input;
    from_computer = output;
    close_pipes();
    test_end();
}
