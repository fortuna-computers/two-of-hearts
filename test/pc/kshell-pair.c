/* Kshell's pair with the emulator's invented peers, by a person and by a script. The computer is this program again, with
 * the whole kernel; its part "test" does what a test can't from outside. */
#include "bluetooth.h"
#include "database.h"
#include "driver.h"
#include "kernel.h"
#include "log.h"
#include "part.h"
#include "pc.h"
#include "script-user.h"

#define MOUSE "02:00:00:00:00:02"

/* ---- The computer ---- */

static Error fail_next(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part, (void)arguments, (void)answer, (void)size;
    bt_fail_next_pairing();
    return OK;
}

/* As a program that pairs the mouse while kshell shows it in its list. */
static void pair_mouse(void *arg)
{
    Database *nearby, *paired;
    DbType type;

    (void)arg;
    CHECK(db_open("/dev/bluetooth/nearby", OPEN_READ, &nearby, NULL, 0) == OK);
    CHECK(db_open("/dev/bluetooth/paired", OPEN_WRITE, &paired, NULL, 0) == OK);
    thread_sleep(2500); /* the list shows it after 1 s */
    WAIT_SOON(db_get_type(nearby, MOUSE, &type) == OK);
    CHECK(db_set_empty(paired, MOUSE, DB_OBJECT) == OK && db_close(paired) == OK);
    db_close(nearby);
    for (;;)
        thread_sleep(FOREVER);
}

static void restart_screen(void *arg)
{
    (void)arg;
    thread_sleep(2500);
    CHECK(driver_restart(&graphics_driver.common) == OK);
    for (;;)
        thread_sleep(FOREVER);
}

static Error start_thread(const char *name, void (*run)(void *))
{
    return thread_create(name, run, NULL, 32768, PRIORITY_NORMAL) ? OK : ERROR_NO_MEMORY;
}

static Error pair_mouse_soon(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part, (void)arguments, (void)answer, (void)size;
    return start_thread("pair-mouse", pair_mouse);
}

static Error restart_screen_soon(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part, (void)arguments, (void)answer, (void)size;
    return start_thread("new-screen", restart_screen);
}

static const Action actions[] = {
    { "fail-next", .run = fail_next },
    { "pair-mouse", .run = pair_mouse_soon },
    { "new-screen", .run = restart_screen_soon },
    { 0 },
};
static Part part = { .name = "test", .actions = actions };

static void run_computer(void)
{
    Database *db;

    log_start();
    part_register(&part);
    kernel_start(platform_drivers);
    WAIT_SOON(db_open("/dev/bluetooth/paired", OPEN_READ, &db, NULL, 0) == OK);
    db_close(db);
    log_info("test", "the computer is ready");
}

/* ---- The user ---- */

static void prompt(void)
{
    EXPECT("kshell> ");
}

static void start_pair(void)
{
    type("pair\r");
    EXPECT("Searching. Put the new device in pairing mode. Esc leaves.\n");
}

/* The number that a list gives to this one, which must come after what was seen. */
static int number_of(const char *name)
{
    char row[64];

    snprintf(row, sizeof row, "  %s ", name);
    EXPECT(row);
    const char *at = text + seen - strlen(row);
    while (at > text && at[-1] != '\n')
        at--;
    int number = atoi(at);
    CHECK(number >= 1 && number <= 99);
    EXPECT("Which one? ");
    return number;
}

static void choose(const char *name)
{
    char keys[16];

    snprintf(keys, sizeof keys, "%d\r", number_of(name));
    type(keys);
}

/* It types its number by itself. */
static void expect_number(void)
{
    EXPECT("Type ");
    const char *number = text + seen;
    EXPECT(" on the new device, then Enter.\n");
    CHECK(strspn(number, "0123456789") == 6 && number[6] == ' ');
}

static void test_nothing_paired(void)
{
    CHECK(strcmp(ASK("pair"), "pair needs somebody at the keys\n") == 0);
    CHECK(strcmp(ASK("pair list"), "Nothing is paired.\n") == 0);
    CHECK(strcmp(ASK("pair forget x"), "x: nothing paired has this name or address; pair list shows them\n") == 0);
    CHECK(strcmp(ASK("pair x"), "usage: pair, pair list, or pair forget NAME\n") == 0);
    CHECK(strcmp(ASK("pair forget"), "usage: pair, pair list, or pair forget NAME\n") == 0);
}

/* The speaker isn't in the list, since there is something else. */
static void test_list(void)
{
    size_t before = seen;

    start_pair();
    EXPECT("1  Test keyboard         keyboard  -50 dBm  close\n"
           "2  Test mouse            mouse     -60 dBm  close\n"
           "3  Test simple keyboard  keyboard  -30 dBm  close\n");
    EXPECT("Which one? ");
    CHECK(strstr(text + before, "speaker") == NULL);
    type("47\r");
    EXPECT("Which one? 47\n47 isn't in the list\n");
    type("0\r");
    EXPECT("0 isn't in the list\n");
    type("\r" "x" "9\177" "8\r"); /* Enter alone, a letter and Backspace */
    EXPECT("\n8 isn't in the list\n");
    type("\033");
    prompt();
    CHECK(strcmp(ASK("pair list"), "Nothing is paired.\n") == 0);
}

static void test_pairing(void)
{
    ASK("do test fail-next");
    start_pair();
    choose("Test keyboard");
    expect_number();
    EXPECT("Test keyboard: a wrong number, or it went away\n");
    choose("Test keyboard"); /* in a new list */
    expect_number();
    EXPECT("Test keyboard is connected.\n");
    prompt();
    CHECK(strcmp(ASK("pair list"), "Test keyboard  02:00:00:00:00:01  keyboard  connected\n") == 0);
    CHECK(strcmp(ASK("pair forget \"Test keyboard\""), "Test keyboard is forgotten.\n") == 0);
}

static void test_given_up(void)
{
    start_pair();
    choose("Test keyboard");
    expect_number();
    type("\033");
    prompt();
    CHECK(strcmp(ASK("pair list"), "Nothing is paired.\n") == 0);
}

static void test_gone(void)
{
    char keys[16];

    ASK("do test pair-mouse");
    start_pair();
    snprintf(keys, sizeof keys, "%d\r", number_of("Test mouse"));
    /* Until a list without it, which comes when it was silent for 10 s. */
    for (bool there = true; there;) {
        EXPECT(" Test simple keyboard ");
        size_t from = seen;
        while (from > 0 && strncmp(text + from, "Which", 5) != 0 && strncmp(text + from, "Searching", 9) != 0)
            from--;
        const char *mouse = strstr(text + from, "Test mouse");
        there = mouse && mouse < text + seen;
    }
    EXPECT("Which one? ");
    type(keys);
    EXPECT("Test mouse isn't in the list any more\n");
    type("\033");
    prompt();
    CHECK(strcmp(ASK("pair forget 02:00:00:00:00:02"), "Test mouse is forgotten.\n") == 0);
}

static void test_new_screen(void)
{
    ASK("do test new-screen");
    start_pair();
    number_of("Test keyboard");
    type("1");
    EXPECT(" since the start\n");
    number_of("Test keyboard");
    EXPECT("1");
    type("\033");
    prompt();
}

/* With all the others connected, the speaker shows, but it refuses. */
static void test_others(void)
{
    start_pair();
    choose("Test simple keyboard");
    EXPECT("Test simple keyboard is connected.\n");
    prompt();
    start_pair();
    choose("Test mouse");
    EXPECT("Test mouse is connected.\n");
    prompt();
    start_pair();
    choose("Test keyboard");
    EXPECT("Test keyboard is connected.\n");
    prompt();
    start_pair();
    choose("Test speaker");
    EXPECT("Test speaker: a wrong number, or it went away\n");
    type("\033");
    prompt();
    CHECK(strcmp(ASK("pair list"), "Test simple keyboard  02:00:00:00:00:04  keyboard  connected\n"
                                   "Test mouse            02:00:00:00:00:02  mouse     connected\n"
                                   "Test keyboard         02:00:00:00:00:01  keyboard  connected\n") == 0);
}

static void test_tab(void)
{
    type("pair f\t\"Test k\t");
    EXPECT("kshell> pair forget \"Test keyboard\" ");
    type("\r");
    EXPECT("Test keyboard is forgotten.\n");
    prompt();
    type("pair forget 02:00:00:00:00:04\t"); /* it is already whole */
    EXPECT("kshell> pair forget 02:00:00:00:00:04 ");
    type("\r");
    EXPECT("Test simple keyboard is forgotten.\n");
    prompt();
}

static void test_off(void)
{
    ASK("set bluetooth.on no");
    type("pair\r");
    EXPECT("Bluetooth is off: set bluetooth.on yes\n");
    prompt();
    CHECK(strstr(ASK("pair list"), "02:00:00:00:00:02  mouse     away\n") != NULL);
    CHECK(strcmp(ASK("pair forget 02:00:00:00:00:02"), "Test mouse is forgotten.\n") == 0);
}

void kernel_main(void)
{
    if (getenv("TEST_CASE")) {
        run_computer();
        return;
    }
    start_with_link();
    test_nothing_paired();
    test_list();
    test_pairing();
    test_given_up();
    test_gone();
    test_new_screen();
    test_others();
    test_tab();
    test_off();
    end_with_link();
    test_end();
}
