/* The actions of a module and of drivers, all fake: finding them, their arguments, their answers,
 * and restart. */
#include "part.h"

#include "driver.h"
#include "test.h"

/* ---- The module ---- */

typedef enum { RED, GREEN, BLUE } Color;
static const char *const color_names[] = { "red", "green", "blue", NULL };

static int runs;
static ValueData got[ACTION_ARGUMENTS_MAX];
static Part *got_part;
static bool answer_was_empty;

static const Value paint_arguments[] = {
    { "color", VALUE_NAMED, .names = color_names },
    { "percent", VALUE_UNSIGNED, .max = 100 },
    { "shift", VALUE_INT, .min = -5, .max = 5 },
    { "wet", .type = VALUE_BOOL },
    { "title", .type = VALUE_TEXT },
    { "why", .type = VALUE_ERROR },
    { 0 },
};
#define PAINT 6

static Error paint(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    runs++;
    got_part = part;
    memcpy(got, arguments, PAINT * sizeof got[0]);
    answer_was_empty = size == 0 || answer[0] == '\0';
    snprintf(answer, size, "painted %s", arguments[4].text);
    return OK;
}

static Error count_run(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    (void)answer;
    (void)size;
    runs++;
    return OK;
}

static Error fail_action(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    snprintf(answer, size, "the paint is dry");
    return ERROR_NO_ANSWER;
}

static atomic_int inside;

/* Ends well only if another thread is in it at the same time. */
static Error meet(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    (void)answer;
    (void)size;
    atomic_fetch_add(&inside, 1);
    for (int i = 0; atomic_load(&inside) < 2 && i < 2000; i++)
        thread_sleep(1);
    return atomic_load(&inside) == 2 ? OK : ERROR_NO_ANSWER;
}

/* One argument of each type of number, without limits, and some with. */
#define NUMBER_ACTION(function_arguments, ...) \
    static const Value function_arguments[] = { { "n", __VA_ARGS__ }, { 0 } }
NUMBER_ACTION(int_arguments, .type = VALUE_INT);
NUMBER_ACTION(unsigned16_arguments, .type = VALUE_UNSIGNED16);
NUMBER_ACTION(unsigned64_arguments, .type = VALUE_UNSIGNED64);
NUMBER_ACTION(int64_arguments, .type = VALUE_INT64);
NUMBER_ACTION(below_zero_arguments, .type = VALUE_INT, .min = -9, .max = -2);

static const Action module_actions[] = {
    { "paint", paint_arguments, "paints it", .run = paint },
    { "fail", .run = fail_action },
    { "meet", .run = meet },
    { "restart", .run = count_run }, /* only drivers have one already */
    { "int", int_arguments, .run = count_run },
    { "unsigned16", unsigned16_arguments, .run = count_run },
    { "unsigned64", unsigned64_arguments, .run = count_run },
    { "int64", int64_arguments, .run = count_run },
    { "below-zero", below_zero_arguments, .run = count_run },
    { 0 },
};

static Lock module_lock;
static Part module = { .name = "module", .lock = &module_lock, .actions = module_actions };
static Part bare = { .name = "bare" };

/* ---- The drivers ---- */

static bool start_works;
static int starts;

static Error start(void)
{
    starts++;
    return OK;
}

static Error start_sometimes(void)
{
    return start_works ? OK : ERROR_NO_ANSWER;
}

static void stop(void)
{
}

static const Action driver_actions[] = { { "count", .run = count_run }, { 0 } };

static Driver good = {
    .part = { .name = "good", .actions = driver_actions }, .start = start, .stop = stop
};
static Driver bad = {
    .part = { .name = "bad", .actions = driver_actions }, .start = start_sometimes, .stop = stop
};
static Driver *const list[] = { &good, &bad, NULL };

/* ---- Help ---- */

static char answer[120];

#define RUN(part, name, ...)                                                                 \
    run_action(part, name, (const char *const[]){ __VA_ARGS__ },                             \
               sizeof((const char *const[]){ __VA_ARGS__ }) / sizeof(const char *))

static Error run_action(Part *part, const char *name, const char *const arguments[], size_t count)
{
    const Action *action = part_action_find(part, name);

    CHECK(action != NULL);
    memset(answer, 'x', sizeof answer);
    return action ? part_action_run(part, action, arguments, (unsigned)count, answer, sizeof answer)
                  : ERROR_GONE;
}

static Error run_bare(Part *part, const char *name)
{
    return run_action(part, name, NULL, 0);
}

static bool answered(const char *expected)
{
    if (strcmp(answer, expected) == 0)
        return true;
    test_print("answered: ");
    test_print(answer);
    test_print("\n");
    return false;
}

/* Refused with this answer, without running. */
static bool refused(Error e, const char *expected)
{
    bool ok = e == ERROR_BAD_REQUEST && answered(expected) && runs == 0;

    runs = 0;
    return ok;
}

/* ---- The tests ---- */

static void test_finding(void)
{
    CHECK(part_action_at(&module, 0) == &module_actions[0]);
    CHECK(part_action_at(&module, 8) == &module_actions[8] && !part_action_at(&module, 9));
    CHECK(part_action_find(&module, "fail") == &module_actions[1]);
    CHECK(part_action_find(&module, "restart") == &module_actions[3]);
    CHECK(!part_action_find(&module, "fai") && !part_action_find(&module, ""));
    CHECK(!part_action_at(&bare, 0) && !part_action_find(&bare, "restart"));

    CHECK(part_action_at(&good.part, 0) == &driver_actions[0]);
    CHECK(strcmp(part_action_at(&good.part, 1)->name, "restart") == 0);
    CHECK(!part_action_at(&good.part, 2));
    CHECK(part_action_find(&good.part, "restart") == part_action_at(&good.part, 1));
}

static void test_arguments(void)
{
    runs = 0;
    CHECK(RUN(&module, "paint", "green", "100", "-5", "yes", "a door", "not answering") == OK);
    CHECK(runs == 1 && got_part == &module && answer_was_empty && answered("painted a door"));
    CHECK(got[0].number == GREEN && got[1].unsigned_number == 100 && got[2].number == -5);
    CHECK(got[3].boolean && strcmp(got[4].text, "a door") == 0 && got[5].error == ERROR_NO_ANSWER);

    /* Without room for an answer. */
    const char *const good_ones[] = { "red", "0", "5", "no", "", "ok" };
    const Action *action = part_action_find(&module, "paint");
    CHECK(part_action_run(&module, action, good_ones, PAINT, NULL, 0) == OK && runs == 2);
    CHECK(part_action_run(&module, action, good_ones, 1, NULL, 0) == ERROR_BAD_REQUEST);
    char small[8];
    CHECK(part_action_run(&module, action, good_ones, 1, small, sizeof small) ==
          ERROR_BAD_REQUEST);
    CHECK(runs == 2 && strcmp(small, "paint n") == 0);
}

static void test_wrong_arguments(void)
{
    static const char long_text[] =
        "1234567890123456789012345678901234567890123456789012345678901234";
#define NEEDS "paint needs 6 arguments, not "
#define NAMES ": color, percent, shift, wet, title, why"
    runs = 0;
    CHECK(refused(run_bare(&module, "paint"), NEEDS "0" NAMES));
    CHECK(refused(RUN(&module, "paint", "red", "1", "1", "no", "x"), NEEDS "5" NAMES));
    CHECK(refused(RUN(&module, "paint", "red", "1", "1", "no", "x", "ok", "7"), NEEDS "7" NAMES));
    CHECK(refused(RUN(&module, "fail", "1"), "fail needs 0 arguments, not 1"));
    CHECK(refused(run_bare(&module, "int"), "int needs 1 argument, not 0: n"));

    CHECK(refused(RUN(&module, "paint", "pink", "1", "1", "no", "x", "ok"),
                  "color must be one of: red green blue"));
    CHECK(refused(RUN(&module, "paint", "red", "101", "1", "no", "x", "ok"),
                  "percent must be a number from 0 to 100"));
    CHECK(refused(RUN(&module, "paint", "red", "many", "1", "no", "x", "ok"),
                  "percent must be a number from 0 to 100"));
    CHECK(refused(RUN(&module, "paint", "red", "1", "-6", "no", "x", "ok"),
                  "shift must be a number from -5 to 5"));
    CHECK(refused(RUN(&module, "paint", "red", "1", "1", "maybe", "x", "ok"),
                  "wet must be yes or no"));
    CHECK(refused(RUN(&module, "paint", "red", "1", "1", "no", long_text, "ok"),
                  "title must be a text of at most 63 characters"));
    CHECK(refused(RUN(&module, "paint", "red", "1", "1", "no", "x", "fine"),
                  "why must be the text of an error"));

    CHECK(refused(RUN(&module, "int", "2147483648"),
                  "n must be a number from -2147483648 to 2147483647"));
    CHECK(refused(RUN(&module, "unsigned16", "65536"), "n must be a number from 0 to 65535"));
    CHECK(refused(RUN(&module, "unsigned64", "-1"),
                  "n must be a number from 0 to 18446744073709551615"));
    CHECK(refused(RUN(&module, "int64", "x"),
                  "n must be a number from -9223372036854775808 to 9223372036854775807"));
    CHECK(refused(RUN(&module, "below-zero", "-1"), "n must be a number from -9 to -2"));
    CHECK(RUN(&module, "below-zero", "-2") == OK && runs == 1 && answered(""));
}

static void test_failing(void)
{
    CHECK(run_bare(&module, "fail") == ERROR_NO_ANSWER && answered("the paint is dry"));
}

static atomic_int second_result;

static void run_meet(void *arg)
{
    (void)arg;
    atomic_store(&second_result, (int)part_action_run(&module, part_action_find(&module, "meet"),
                                                      NULL, 0, NULL, 0));
}

static void test_two_threads(void)
{
    atomic_store(&second_result, -1);
    CHECK(thread_create("second", run_meet, NULL, 8192, PRIORITY_NORMAL) != NULL);
    CHECK(run_bare(&module, "meet") == OK);
    for (int i = 0; atomic_load(&second_result) == -1 && i < 3000; i++)
        thread_sleep(1);
    CHECK(atomic_load(&second_result) == OK);
}

static bool counts_are(Driver *driver, PartPhase phase, unsigned errors, unsigned restarts)
{
    PartStatus status;
    PartCounts counts;

    part_status(&driver->part, &status);
    part_counts(&driver->part, &counts);
    return status.phase == phase && counts.errors == errors && counts.restarts == restarts;
}

static void test_restart(void)
{
    CHECK(starts == 1 && counts_are(&good, PART_WORKING, 0, 0));
    CHECK(run_bare(&good.part, "restart") == OK && answered(""));
    CHECK(starts == 2 && counts_are(&good, PART_WORKING, 0, 1));
    CHECK(RUN(&good.part, "restart", "now") == ERROR_BAD_REQUEST && starts == 2);

    runs = 0;
    CHECK(counts_are(&bad, PART_FAILED, 1, 0));
    CHECK(run_bare(&bad.part, "count") == ERROR_GONE && runs == 0);
    CHECK(run_bare(&bad.part, "restart") == ERROR_NO_ANSWER);
    CHECK(counts_are(&bad, PART_FAILED, 2, 1));
    start_works = true;
    CHECK(run_bare(&bad.part, "restart") == OK && counts_are(&bad, PART_WORKING, 2, 2));
    CHECK(run_bare(&bad.part, "count") == OK && runs == 1);
}

static void test_stopped(void)
{
    runs = 0;
    CHECK(run_bare(&good.part, "count") == OK && runs == 1);
    drivers_stop();
    CHECK(run_bare(&good.part, "count") == ERROR_GONE && runs == 1);
    CHECK(run_bare(&good.part, "restart") == ERROR_GONE && starts == 2);
}

void kernel_main(void)
{
    lock_init(&module_lock);
    part_register(&module);
    part_register(&bare);
    drivers_start(list);

    test_finding();
    test_arguments();
    test_wrong_arguments();
    test_failing();
    test_two_threads();
    test_restart();
    test_stopped();
    test_end();
}
