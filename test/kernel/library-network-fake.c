/* base2h, the network, by test/programs/library-network.c, with a network of the test's own: addresses that don't
 * answer, several of one name, and time that passes only here. */
#include "network-driver.h"
#include "program-tests.h"

#include "net/internal.h"
#include "stream.h"

static _Atomic uint64_t now_us = 1000000;

static uint64_t give_time(void)
{
    return atomic_load(&now_us);
}

/* In the folder, where the server is too. */
static bool visitors_are(int count)
{
    const char *names = names_in("/net/tcp/connections");
    int spaces = 0;

    for (const char *at = names; *at; at++)
        spaces += *at == ' ';
    return spaces == 1 + count;
}

/* One that nobody took in 30 s is gone, and the next one comes. */
static void test_late_visitor(void)
{
    Started s;
    Stream *go;

    next_visitor = 50000;
    start_waiting(&s, "L", NULL, NULL);
    visit(80, 1);
    WAIT_SOON(visitors_are(1));
    CHECK(visitors_are(1));
    atomic_fetch_add(&now_us, 31 * UINT64_C(1000000));
    net_wake();
    WAIT_SOON(visitors_are(0));
    CHECK(visitors_are(0));
    visit(80, 1);
    WAIT_SOON(visitors_are(1));
    CHECK(stream_open("/shared/go", OPEN_WRITE, &go, 0) == OK && stream_write(go, "!", 1, NULL, 1000) == OK);
    wait_end(&s);
    check_worked("L", &s.end);
    CHECK(stream_close(go) == OK);
    wait_programs(0);
}

void kernel_main(void)
{
    lock_init(&fake_lock);
    program_tests_init("library-network");
    net_set_time(give_time);
    check_works("0", NULL, NULL);
    drivers_start(fake_drivers);
    create_shared("go", "stream", "queue", NULL, 64);
    for (int i = 0; i < 3; i++) { /* the second time, all has been there once */
        size_t before = settled_memory();

        set_events_first(i == 1); /* the events come before the calls end */
        check_works("C", NULL, NULL);
        check_works("N", NULL, NULL);
        test_late_visitor();
        if (i > 0)
            check_memory(before);
    }
    CHECK(atomic_load(&fakes_open) == 0);
    test_end();
}
