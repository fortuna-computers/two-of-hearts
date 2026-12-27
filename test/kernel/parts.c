/* The list of parts: two modules and two drivers, one of which doesn't start. */
#include "part.h"

#include "driver.h"
#include "test.h"

static Error start(void)
{
    return OK;
}

static Error fail(void)
{
    return ERROR_NO_ANSWER;
}

static void stop(void)
{
}

static Part first = { .name = "first" }, second = { .name = "second" };
static Driver good = { .part = { .name = "good" }, .start = start, .stop = stop };
static Driver bad = { .part = { .name = "bad" }, .start = fail, .stop = stop };
static Driver *const list[] = { &good, &bad, NULL };

static bool has_status(Part *part, PartPhase phase, Error error)
{
    PartStatus s;

    part_status(part, &s);
    return s.phase == phase && s.error == error && s.cause == NULL;
}

static bool has_counts(Part *part, unsigned errors, Error last_error)
{
    PartCounts c;

    part_counts(part, &c);
    return c.errors == errors && c.restarts == 0 && c.last_error == last_error &&
           (c.last_error_us > 0) == (errors > 0) && c.last_error_us <= time_now_us();
}

static void test_module(void)
{
    CHECK(has_status(&first, PART_STOPPED, OK));
    part_register(&first);
    part_register(&second);
    CHECK(has_status(&first, PART_WORKING, OK) && has_counts(&first, 0, OK));

    part_set_failed(&first, ERROR_NO_MEMORY);
    CHECK(has_status(&first, PART_FAILED, ERROR_NO_MEMORY));
    part_set_failed(&first, OK);
    CHECK(has_status(&first, PART_WORKING, OK));
    CHECK(has_counts(&first, 0, OK)); /* only part_count_error counts */

    part_count_error(&first, ERROR_NO_MEMORY);
    part_count_error(&first, ERROR_DISK_DAMAGED);
    CHECK(has_counts(&first, 2, ERROR_DISK_DAMAGED));
    CHECK(has_status(&first, PART_WORKING, OK));
    CHECK(has_status(&second, PART_WORKING, OK) && has_counts(&second, 0, OK));
}

/* As part_next, but without the part that only the test build has at this moment. */
static Part *next_part(Part *part)
{
    do
        part = part_next(part);
    while (part && strcmp(part->name, "pc-link") == 0);
    return part;
}

static void test_list(void)
{
    Part *const expected[] = { &first, &second, &good.part, &bad.part };
    Part *part = NULL;

    for (size_t i = 0; i < sizeof expected / sizeof expected[0]; i++) {
        CHECK((part = next_part(part)) == expected[i]);
        CHECK(part_find(expected[i]->name) == expected[i]);
    }
    CHECK(next_part(part) == NULL);
    CHECK(part_find("goo") == NULL && part_find("") == NULL);
}

void kernel_main(void)
{
    CHECK(next_part(NULL) == NULL && part_find("first") == NULL);
    test_module();
    drivers_start(list);
    test_list();
    CHECK(has_status(&good.part, PART_WORKING, OK) && has_counts(&good.part, 0, OK));
    CHECK(has_status(&bad.part, PART_FAILED, ERROR_NO_ANSWER));
    CHECK(has_counts(&bad.part, 1, ERROR_NO_ANSWER));

    drivers_stop();
    CHECK(has_status(&good.part, PART_STOPPED, OK));
    CHECK(has_status(&first, PART_WORKING, OK)); /* only drivers stop */
    test_end();
}
