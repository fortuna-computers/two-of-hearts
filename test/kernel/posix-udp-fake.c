/* Names, interfaces and a network without room in posix.1, by test/programs/posix-udp.c, with a network of the test's
 * own. What needs no network is in posix-sockets.c. */
#include "network-driver.h"
#include "program-tests.h"

#include "stream.h"

static void test_without_room(void)
{
    Started s;
    Stream *go;
    char byte;
    size_t got;

    CHECK(stream_open("/shared/go", OPEN_READ, &go, 0) == OK);
    set_udp_full(true);
    start_program(&s, "r", NULL, NULL);
    CHECK(stream_read(go, &byte, 1, &got, 20000) == OK);
    thread_sleep(50); /* it waits by now */
    set_udp_full(false);
    wait_end(&s);
    check_worked("r", &s.end);
    CHECK(stream_close(go) == OK);
    wait_programs(0);
}

void kernel_main(void)
{
    lock_init(&fake_lock);
    program_tests_init("posix-udp");
    drivers_start(fake_drivers);
    set_ethernet(true);
    create_shared("go", "stream", "queue", NULL, 64);
    for (int i = 0; i < 3; i++) { /* the second time, all has been there once */
        size_t before = settled_memory();

        check_works("n", NULL, NULL);
        test_without_room();
        set_online(false); /* the Wi-Fi */
        set_ethernet(false);
        check_works("f", NULL, NULL);
        set_online(true);
        set_ethernet(true);
        if (i > 0)
            check_memory(before);
    }
    CHECK(atomic_load(&fakes_open) == 0);
    test_end();
}
