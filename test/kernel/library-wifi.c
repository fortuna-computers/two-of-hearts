/* base2h, Wi-Fi, by a program that uses the library, test/programs/library-wifi.c, with a Wi-Fi and a time that do
 * what this test says. */
#include "program-tests.h"

#include "settings-tests.h"
#include "wifi-tests.h"

#include "module.h"

#define SETTINGS "/net/wifi/settings"

/* In all the passwords, to look for them where they can't be. */
#define SECRET "s3cr3t"

#define ODD_NAME "a/b~ caf\xc3\xa9"
#define ODD_KEY "a~1b~0 caf\xc3\xa9"

static Database *settings;

static void check_result(Started *s, Error expected)
{
    wait_end(s);
    CHECK(s->end.reason == PROCESS_FINISHED && s->end.result == (int)expected);
    if (s->end.result != (int)expected)
        log_error("test", "the join gave %d, not %d", s->end.result, (int)expected);
}

static void check_run(const char *letter, const char *name, const char *password, Error expected)
{
    size_t others = processes_list(NULL, 0);
    Started s;

    start_program(&s, letter, name, password);
    check_result(&s, expected);
    wait_programs(others);
}

/* Starts a join, and waits until the driver is asked. */
static void start_join(Started *s, const char *name, const char *password)
{
    forget_calls();
    start_program(s, "j", name, password);
    WAIT_SOON(is_joining());
    CHECK(is_joining());
}

static void forget_all(void)
{
    static const char *const keys[] = { "home", "work", "gone", "slow", ODD_KEY };

    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++)
        forget(keys[i]);
    THREAD(WIFI_IDLE);
    forget_calls();
}

static void test_join(void)
{
    Started s;

    start_join(&s, "home", SECRET "1");
    CALLED("join=home/" SECRET "1 ");
    answer(OK);
    check_result(&s, OK);
    STATE("home", "connected");

    /* Open, with a name that a key writes in another way. */
    start_join(&s, ODD_NAME, NULL);
    CALLED("left join=" ODD_NAME " ");
    answer(OK);
    check_result(&s, OK);
    STATE(ODD_KEY, "connected");

    /* Again, with another password, and then with none. */
    start_join(&s, "home", SECRET "2");
    CALLED("left join=home/" SECRET "2 ");
    answer(OK);
    check_result(&s, OK);
    start_join(&s, "home", "");
    CALLED("left join=home ");
    answer(OK);
    check_result(&s, OK);

    /* A wrong password is tried three times. It stays in `known`. */
    start_join(&s, "work", SECRET "3");
    for (int i = 0; i < 3; i++) {
        CALLED(i == 0 ? "left join=work/" SECRET "3 " : "join=work/" SECRET "3 ");
        answer(ERROR_WIFI_WRONG_PASSWORD);
    }
    check_result(&s, ERROR_WIFI_WRONG_PASSWORD);
    CHECK(state_is("work", "failed"));
    WAIT_SOON(is_joining()); /* back to the one before */
    answer(OK);
    STATE("home", "connected");

    /* Not in range, and no answer. */
    start_join(&s, "gone", NULL);
    answer(ERROR_WIFI_NOT_IN_RANGE);
    check_result(&s, ERROR_WIFI_NOT_IN_RANGE);
    WAIT_SOON(is_joining());
    answer(OK);
    STATE("home", "connected");
    start_join(&s, "slow", NULL);
    pass_ms(35000);
    check_result(&s, ERROR_WIFI_NOT_IN_RANGE);
    WAIT_SOON(is_joining());
    answer(OK);
    STATE("home", "connected");
    forget_all();
}

static void test_meanwhile_and_limits(void)
{
    Started s;

    start_join(&s, "home", SECRET);
    check_run("j", "work", SECRET, ERROR_IN_USE);
    answer(OK);
    check_result(&s, OK);

    /* The limit passes, and the joining goes on. */
    forget_calls();
    check_run("l", "work", NULL, ERROR_TIME_LIMIT);
    WAIT_SOON(is_joining());
    CHECK(state_is("work", "joining"));
    answer(OK);
    STATE("work", "connected");
    check_run("0", "slow", NULL, ERROR_TIME_LIMIT);
    WAIT_SOON(is_joining());
    CHECK(state_is("slow", "joining"));

    /* Which forgetting gives up. */
    check_run("f", "slow", NULL, OK);
    CHECK(type_error(known, "slow") == ERROR_NOT_FOUND);
    check_run("f", "slow", NULL, ERROR_NOT_FOUND);
    forget_all();
}

static void test_forget(void)
{
    Started s;

    start_join(&s, ODD_NAME, SECRET);
    answer(OK);
    check_result(&s, OK);
    forget_calls();
    check_run("f", ODD_NAME, NULL, OK);
    CHECK(type_error(known, ODD_KEY) == ERROR_NOT_FOUND);
    forget_all();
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

    forget_calls();
    start_program(&s, "s", NULL, NULL);
    wait_waiting(&s, before + 1);
    WAIT_SOON(is_searching());
    hear("home", -60);
    hear("a/b~ c", -71);
    hear("caf\xc3\xa9", -80);
    wait_waiting(&s, before + 2);
    thread_sleep(100); /* until it waits */
    hear("home", -61); /* a change */
    wait_waiting(&s, before + 3);
    pass_ms(60000); /* all go, silent for too long */
    check_result(&s, OK);
    CALLED("search stop "); /* it searched while it was open */
}

static void test_radio_off(void)
{
    CHECK(set_bool(settings, "on", false) == OK);
    THREAD(WIFI_OFF);
    check_run("j", "home", NULL, ERROR_BAD_REQUEST);
    CHECK(set_bool(settings, "on", true) == OK);
    THREAD(WIFI_IDLE);
}

void kernel_main(void)
{
    static Driver *const all[] = { &driver.common, &wifi_fake_driver.common, NULL };

    lock_init(&wifi_fake_lock);
    lock_init(&time_lock);
    make_card(&cards[0], 8000, 2); /* 4 MB */
    cards[0].inserted_at_start = true;
    program_tests_init("library-wifi");
    net_set_time(give_time);
    check_works("n", NULL, NULL);
    drivers_start(all);
    fs_start();
    known = open_db(KNOWN, OPEN_WRITE);
    settings = open_db(SETTINGS, OPEN_WRITE);
    settings_start();
    THREAD(WIFI_IDLE);

    for (int i = 0; i < 3; i++) { /* the second time, all has been there once */
        size_t before = settled_memory();

        check_works("b", NULL, NULL);
        test_join();
        test_meanwhile_and_limits();
        test_forget();
        test_search();
        test_radio_off();
        if (i > 1)
            check_memory(before);
    }
    CHECK(logged_times("Wi-Fi: joined home") > 0 && logged_times(SECRET) == 0);
    CHECK(db_close(known) == OK && db_close(settings) == OK);
    drivers_stop();
    test_end();
}
