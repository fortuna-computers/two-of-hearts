/* base2h, Bluetooth, by a program that uses the library, test/programs/library-bluetooth.c, with a radio that does what
 * this test says. */
#include "program-tests.h"

#include "bluetooth-radio.h"

#include "bluetooth/internal.h"
#include "bluetooth/nearby.h"

#define SECOND_US 1000000

#define ONE "C0:00:00:00:00:01"

static void run_for(const char *letter, const char *more, int expected)
{
    ProcessEnd end = run_program(letter, more, NULL);

    CHECK(end.reason == PROCESS_FINISHED && end.result == expected);
    if (end.result != expected)
        log_error("test", "%s %s gave %d, not %d", letter, more ? more : "", end.result, expected);
}

static void check_result(Started *s, int expected)
{
    wait_end(s);
    CHECK(s->end.reason == PROCESS_FINISHED && s->end.result == expected);
    if (s->end.result != expected)
        log_error("test", "it gave %d, not %d", s->end.result, expected);
}

static void wait_logged(Started *s, const char *text, int times)
{
    WAIT_SOON(logged_times(text) >= times || atomic_load(&s->ended));
    CHECK(logged_times(text) >= times);
}

/* Starts a pairing by the program, and waits until the driver is at it and the program has said so. */
static void start_program_pairing(Started *s, const char *address)
{
    int before = logged_times("step: runs\n");

    start_program(s, "p", address, NULL);
    wait_logged(s, "step: runs\n", before + 1);
    WAIT_SOON(is_pairing());
    CHECK(is_pairing());
}

static void forget_all(void)
{
    for (unsigned i = 1; i <= 24; i++)
        forget(i);
    WAIT_SOON(radio_has(0) && !is_pairing() && saved_count() == 0);
    CHECK(count_in(paired) == 0);
}

static void test_number(void)
{
    Started s;
    int numbers = logged_times("step: number 000042\n"), done = logged_times("step: done\n");

    found(1, "RK302", BLUETOOTH_KEYBOARD, -70);
    start_program_pairing(&s, "c0:00:00:00:00:01"); /* small letters */
    bluetooth_type_number_event(device, 42);
    wait_logged(&s, "step: number 000042\n", numbers + 1);
    end_well(1, "");
    check_result(&s, 0);
    CHECK(logged_times("step: done\n") == done + 1 && state_is(1, "connected"));

    /* Already connected. */
    run_for("p", ONE, 100 + ERROR_BAD_REQUEST);
    forget_all();
}

static void test_endings(void)
{
    Started s;

    /* So close that it needs no number. */
    found(1, "", BLUETOOTH_MOUSE, -50);
    start_program_pairing(&s, ONE);
    end_well(1, "");
    check_result(&s, 0);
    forget_all();

    int before = logged_times("step: failed too far: hold it closer and try again\n");
    found(1, "", BLUETOOTH_KEYBOARD, -70);
    start_program_pairing(&s, ONE);
    end_badly(ERROR_BLUETOOTH_NO_NUMBER);
    check_result(&s, 1);
    CHECK(logged_times("step: failed too far: hold it closer and try again\n") == before + 1);

    /* Refused, which is tried over the one that failed. The entry stays as the kernel leaves it. */
    before = logged_times("step: failed a wrong number, or it went away\n");
    start_program_pairing(&s, ONE);
    end_badly(ERROR_BLUETOOTH_NOT_PAIRED);
    check_result(&s, 1);
    CHECK(logged_times("step: failed a wrong number, or it went away\n") == before + 1 && state_is(1, "failed"));

    before = logged_times("step: failed the radio was turned off\n");
    start_program_pairing(&s, ONE);
    set_setting("on", false);
    check_result(&s, 1);
    CHECK(logged_times("step: failed the radio was turned off\n") == before + 1);
    run_for("p", ONE, 100 + ERROR_BAD_REQUEST);
    set_setting("on", true);
    WAIT_SOON(radio_has(0));

    /* Somebody else removes it. */
    found(1, "", BLUETOOTH_KEYBOARD, -70);
    start_program_pairing(&s, ONE);
    CHECK(forget(1) == OK);
    check_result(&s, 100 + ERROR_GONE);
    WAIT_SOON(!is_pairing());
    forget_all();
}

static void test_closing(void)
{
    Started s;

    /* Given up before it ended. */
    found(1, "", BLUETOOTH_KEYBOARD, -70);
    run_for("g", ONE, 0);
    CHECK(count_in(paired) == 0);
    WAIT_SOON(!is_pairing());
    CHECK(!is_pairing());

    /* It ended, and the program didn't ask: it stays. */
    int waiting = logged_times(": waiting\n");
    start_program(&s, "h", ONE, NULL);
    wait_logged(&s, ": waiting\n", waiting + 1);
    WAIT_SOON(is_pairing());
    end_well(1, "one");
    check_result(&s, 0);
    CHECK(state_is(1, "connected"));
    forget_all();
}

static void test_limits(void)
{
    Started s;

    run_for("p", "C0:00:00:00:00:07", 100 + ERROR_NOT_FOUND);

    found(1, "", BLUETOOTH_KEYBOARD, -70);
    found(2, "", BLUETOOTH_KEYBOARD, -70);
    start_program_pairing(&s, ONE);
    run_for("p", "C0:00:00:00:00:02", 100 + ERROR_IN_USE);
    end_well(1, "");
    check_result(&s, 0);
    forget_all();

    for (unsigned i = 1; i <= PAIRED_MAX; i++)
        pair_well(i);
    found(20, "", BLUETOOTH_KEYBOARD, -70);
    run_for("p", "C0:00:00:00:00:14", 100 + ERROR_NO_MEMORY);
    forget_all();
}

static void test_list(void)
{
    run_for("l", NULL, 0);

    pair_well(1);
    found(2, "", BLUETOOTH_MOUSE, -50);
    start_pairing(2);
    end_well(2, "rat");
    connect(2, false);
    /* One that failed, and one whose pairing runs, aren't listed. */
    found(3, "", BLUETOOTH_KEYBOARD, -70);
    start_pairing(3);
    end_badly(ERROR_BLUETOOTH_NOT_PAIRED);
    found(4, "", BLUETOOTH_KEYBOARD, -70);
    start_pairing(4);

    int one = logged_times("paired: C0:00:00:00:00:01 one keyboard\n");
    int two = logged_times("paired: C0:00:00:00:00:02 rat keyboard\n");
    int connected = logged_times("is: C0:00:00:00:00:01 connected\n");
    int away = logged_times("is: C0:00:00:00:00:02 away\n");
    run_for("l", NULL, 2);
    CHECK(logged_times("paired: C0:00:00:00:00:01 one keyboard\n") == one + 1);
    CHECK(logged_times("paired: C0:00:00:00:00:02 rat keyboard\n") == two + 1);
    CHECK(logged_times("is: C0:00:00:00:00:01 connected\n") == connected + 1);
    CHECK(logged_times("is: C0:00:00:00:00:02 away\n") == away + 1);

    run_for("f", "c0:00:00:00:00:02", OK);
    CHECK(type_error(paired, key(2, "")) == ERROR_NOT_FOUND);
    run_for("f", "C0:00:00:00:00:02", ERROR_NOT_FOUND);
    run_for("l", NULL, 1);
    forget_all();
}

/* The driver was told, and what was nearby is forgotten. */
static bool is_radio_off(void)
{
    lock(&radio_lock);
    bool off = !radio.on;
    unlock(&radio_lock);
    lock(&bluetooth_lock);
    off = off && !nearby_peers_first;
    unlock(&bluetooth_lock);
    return off;
}

static void test_radio(void)
{
    run_for("r", "0", OK);
    CHECK(part_says("on", false));
    WAIT_SOON(is_radio_off()); /* or else the next may come before it, and the radio stays on */
    CHECK(is_radio_off());
    run_for("r", "1", OK);
    CHECK(part_says("on", true));
    WAIT_SOON(radio_has(0));
}

static void wait_waiting(Started *s, int times)
{
    WAIT_SOON(logged_times(": waiting\n") >= times || atomic_load(&s->ended));
    CHECK(!atomic_load(&s->ended));
}

static void test_search(void)
{
    int before = logged_times(": waiting\n");
    Started s;

    start_program(&s, "s", NULL, NULL);
    wait_waiting(&s, before + 1);
    WAIT_SOON(is_searching());
    found(1, "RK302", BLUETOOTH_KEYBOARD, -61);
    found(2, "", BLUETOOTH_MOUSE, -50);
    found(3, "pad", BLUETOOTH_OTHER, 0);
    wait_waiting(&s, before + 2);
    thread_sleep(100); /* until it waits */
    found(1, "", BLUETOOTH_KEYBOARD, -40); /* a change */
    wait_waiting(&s, before + 3);
    lock(&bluetooth_lock);
    nearby_peers_check_time(time_now_us() + 10 * SECOND_US); /* all go, silent for too long */
    unlock(&bluetooth_lock);
    check_result(&s, 0);
    WAIT_SOON(!is_searching()); /* it searched while it was open */
    CHECK(!is_searching());
}

void kernel_main(void)
{
    static Driver *all[] = { &radio_driver.common, &nvram_fake.common, &fake_keyboard_driver.common, NULL };

    init_fakes();
    has_keyboard = true; /* or else the start without one would search and pair too */
    program_tests_init("library-bluetooth");
    check_works("n", NULL, NULL);
    drivers_start(all);
    fs_start();
    settings_start();
    WAIT_SOON(is_there());
    paired = open_db(PAIRED, OPEN_WRITE);
    WAIT_SOON(radio_has(0));

    for (int i = 0; i < 3; i++) { /* the second time, all has been there once */
        size_t before = settled_memory();

        check_works("b", NULL, NULL);
        test_number();
        test_endings();
        test_closing();
        test_limits();
        test_list();
        test_radio();
        test_search();
        if (i > 1)
            check_memory(before);
    }
    lock(&radio_lock);
    CHECK(radio.mistakes == 0);
    unlock(&radio_lock);
    db_abandon(paired);
    drivers_stop();
    test_end();
}
