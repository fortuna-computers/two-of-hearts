/* Kshell's run and kill, by a script and by a person. The computer is this program again; its part
 * "starter" starts programs, which are then paused, since kshell is open. */
#include "driver.h"
#include "kernel.h"
#include "kshell.h"
#include "log.h"
#include "module.h"
#include "part.h"
#include "process.h"
#include "resolver.h"
#include "script-user.h"

/* ---- The computer ---- */

static void on_end(int number, const ProcessEnd *end, void *arg)
{
    (void)arg;
    log_info("test", "program %d ended, reason %d", number, end->reason);
}

static Error start(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    size_t file_size;
    int number = 0;
    void *file = program_file(arguments[0].text, &file_size);
    CodeStatus status = process_start_file(arguments[0].text, file, file_size, NULL, on_end, NULL,
                                           &number);

    (void)part;
    mem_free(file);
    snprintf(answer, size, "%d", number);
    return status == CODE_OK ? OK : ERROR_BAD_REQUEST;
}

static const Value start_arguments[] = { { "NAME", .type = VALUE_TEXT }, { 0 } };
static const Action actions[] = {
    { "start", .arguments = start_arguments, .run = start },
    { 0 },
};
static Part starter = { .name = "starter", .actions = actions };

static void run_computer(void)
{
    resolver_init();
    modules_init();
    part_register(&starter);
    drivers_start(platform_drivers);
    kshell_init();
    log_info("test", "the computer is ready");
}

/* ---- The user ---- */

/* How far log-count has come. */
static int last_count(void)
{
    int count = -1;

    for (char *line = strstr(ASK("log"), "log-count: count "); line;
         line = strstr(line + 1, "log-count: count "))
        sscanf(line, "log-count: count %d", &count);
    return count;
}

static bool stands_still(void)
{
    int before = last_count();

    thread_sleep(100);
    return last_count() == before;
}

/* The milliseconds of "The programs ran for 0.203 s.", which is all of the answer. */
static unsigned ran_ms(const char *answer)
{
    unsigned seconds = 0, ms = 0;
    int end = 0;

    CHECK(sscanf(answer, "The programs ran for %u.%3u s.\n%n", &seconds, &ms, &end) == 2);
    CHECK(end > 0 && answer[end] == '\0');
    return seconds * 1000 + ms;
}

static void test_run(void)
{
    CHECK(strcmp(ASK("do starter start log-count"), "1\n") == 0);
    CHECK(stands_still() && last_count() == -1); /* it hasn't begun */

    uint64_t start = time_now_us();
    unsigned ms = ran_ms(ASK("run 200"));
    unsigned most = (unsigned)((time_now_us() - start) / 1000);
    CHECK(ms >= 200 && ms <= most);
    CHECK(ms < 300 || most >= 300); /* only a busy PC makes it longer */
    int count = last_count();
    CHECK(count > 5);
    CHECK(stands_still() && last_count() == count);
    ran_ms(ASK("run 200"));
    CHECK(last_count() > count);
    CHECK(stands_still());
}

static void test_wrong_times(void)
{
    static const char limits[] = ": not a number of milliseconds, from 1 to 3600000\n";
    static const char *const wrong[] = { "0", "3600001", "x", "-5", "1.5" };
    int count = last_count();

    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        char command[32], answer[80];

        snprintf(command, sizeof command, "run %s", wrong[i]);
        snprintf(answer, sizeof answer, "%s%s", wrong[i], limits);
        CHECK(strcmp(ASK(command), answer) == 0);
    }
    CHECK(strcmp(ASK("run"), "run needs a time in a script\n") == 0);
    CHECK(last_count() == count);
}

/* Over 5 s, but nothing is stuck. */
static void test_long_run(void)
{
    size_t before = seen;

    CHECK(ran_ms(ASK("run 6000")) >= 6000);
    CHECK(strstr(text + before, "taking long") == NULL);
    CHECK(strstr(text + before, "are running") == NULL); /* only for a person */
}

static void test_ends_during_run(void)
{
    CHECK(strcmp(ASK("do starter start sleep-short"), "2\n") == 0);
    CHECK(strcmp(ASK("do starter start null-call"), "3\n") == 0);
    char *list = ASK("ps");
    CHECK(strstr(list, "     2  sleep-short") && strstr(list, "     3  null-call"));
    ran_ms(ASK("run 1000"));
    list = ASK("ps");
    CHECK(strstr(list, "     1  log-count"));
    CHECK(!strstr(list, "sleep-short") && !strstr(list, "null-call"));
    list = ASK("ps 1");
    CHECK(strstr(list, "number      1\n") && strstr(list, "\nname        log-count\n") && strstr(list, "\nthread 1    main: "));
    CHECK(strstr(ASK("log"), "program 2 ended, reason 0\n"));
    CHECK(strstr(ASK("log"), "null-call (3) crashed: "));
}

static void check_kill(const char *name, int number)
{
    char command[64], wanted[80];

    snprintf(command, sizeof command, "do starter start %s", name);
    snprintf(wanted, sizeof wanted, "%d\n", number);
    CHECK(strcmp(ASK(command), wanted) == 0);
    ran_ms(ASK("run 100"));
    snprintf(command, sizeof command, "kill %d", number);
    snprintf(wanted, sizeof wanted, "%d ended\n", number);
    CHECK(strcmp(ASK(command), wanted) == 0);
    snprintf(wanted, sizeof wanted, "program %d ended, reason 2\n", number); /* PROCESS_STOPPED */
    CHECK(strstr(ASK("log"), wanted));
    snprintf(wanted, sizeof wanted, "%d: no program has this number; ps lists them\n", number);
    CHECK(strcmp(ASK(command), wanted) == 0);
}

static void test_kill(void)
{
    const char *sanitize = getenv("SANITIZE");

    check_kill("sleep-forever", 4);
    check_kill("call-loop", 5);
    CHECK(strcmp(ASK("do starter start stuck"), "6\n") == 0); /* it never began */
    CHECK(strcmp(ASK("kill 6"), "6 ended\n") == 0);
    if (!sanitize || !*sanitize) /* ThreadSanitizer can't pause it: see test/platform/stuck.c */
        check_kill("stuck", 7);
    CHECK(strcmp(ASK("kill 0"), "0: no program has this number; ps lists them\n") == 0);
    CHECK(strcmp(ASK("kill 99999999999"),
                 "99999999999: no program has this number; ps lists them\n") == 0);
    CHECK(strcmp(ASK("kill x"), "x: no program has this number; ps lists them\n") == 0);
    CHECK(strcmp(ASK("kill"), "usage: kill NUMBER\n") == 0);

    CHECK(strstr(ASK("ps"), "     1  log-count")); /* the others weren't touched */
    CHECK(strcmp(ASK("kill 1"), "1 ended\n") == 0);
    CHECK(strcmp(ASK("ps"), "No program is running.\n") == 0);
}

/* A script's line only pauses, whatever it says. It gets no answer. */
static void test_script_pauses(void)
{
    type("run\r");
    EXPECT("The programs are running. A key pauses them.");
    size_t before = seen;
    type("\001show\r");
    EXPECT("The programs ran for ");
    EXPECT("kshell> ");
    CHECK(strcmp(ASK(""), "") == 0);
    CHECK(strstr(text + before, "\002show") == NULL && strstr(text + before, "starter") == NULL);
}

void kernel_main(void)
{
    if (getenv("TEST_CASE")) {
        run_computer();
        return;
    }
    start_with_link();
    test_run();
    test_wrong_times();
    test_long_run();
    test_ends_during_run();
    test_kill();
    test_script_pauses();
    end_with_link();
    test_end();
}
