/* Commands that a script gives to kshell over the link: the exact bytes of the answers. The
 * computer is this program again, as in kshell.c. */
#include <inttypes.h>

#include "computer.h"
#include "driver.h"
#include "internal.h"
#include "kernel.h"
#include "kshell.h"
#include "log.h"
#include "platform_limits.h"
#include "process.h"
#include "resolver.h"
#include "script-user.h"

#define LINES 300 /* of the log: more than a page */

/* ---- The computer ---- */

static void run_computer(void)
{
    static char block[65536];

    resolver_init();
    processes_init();
    drivers_start(platform_drivers);
    kshell_init();
    memset(block, 'x', sizeof block);
    for (int i = 0; i < LINES; i++)
        log_info("test", "line %d", i);
    log_info("test", "block at %" PRIxPTR " ready", (uintptr_t)block);
}

/* ---- The script ---- */

static void test_answers(void)
{
    char command[64], line[32];
    char *answer;

    CHECK(strcmp(ASK(""), "") == 0);
    CHECK(strstr(ASK("help log"), "shows the kernel's log\n") != NULL);
    CHECK(strstr(ASK("show"), "\nsound ") != NULL);
    CHECK(strstr(ASK("ls /"), "dev\n") != NULL); /* show, ls and log: without colors */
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

/* This computer has no module bluetooth. */
static void test_pair(void)
{
    CHECK(strcmp(ASK("pair"), "pair needs somebody at the keys\n") == 0);
    CHECK(strcmp(ASK("pair list"), "there is no Bluetooth\n") == 0);
    CHECK(strcmp(ASK("pair forget x"), "there is no Bluetooth\n") == 0);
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
    if (getenv("TEST_CASE")) {
        run_computer();
        return;
    }
    start_with_link();

    test_answers();
    test_pair();
    test_too_long();
    test_person();
    test_less();
    test_close();

    end_with_link();
    test_end();
}
