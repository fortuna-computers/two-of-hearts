/* Kshell's wifi and ping, by a script and by a person, with the emulator's networks: Hearts, whose password is
 * PASSWORD, Cafe, which is open, and Neighbor, which refuses all. The computer is this program again. */
#include "driver.h"
#include "fs.h"
#include "kernel.h"
#include "kshell.h"
#include "log.h"
#include "module.h"
#include "net/net-clock.h"
#include "part.h"
#include "pc.h"
#include "resolver.h"
#include "script-user.h"
#include "settings.h"

#define PASSWORD "twoofhearts"
#define WRONG "wrongwrong"

/* ---- The computer ---- */

static Error fail_start(void)
{
    return ERROR_NO_ANSWER;
}

/* From here on it has no Wi-Fi. */
static Error lose_wifi(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part, (void)arguments, (void)answer, (void)size;
    wifi_driver.common.start = fail_start;
    driver_restart(&wifi_driver.common);
    return OK;
}

static const Action actions[] = { { "lose", .run = lose_wifi }, { 0 } };
static Part part = { .name = "test", .actions = actions };

static void run_computer(void)
{
    net_clock_turn_off();
    resolver_init();
    modules_init();
    part_register(&part);
    drivers_start(platform_drivers);
    fs_start();
    settings_start();
    kshell_init();
    log_info("test", "the computer is ready");
}

/* ---- What both see ---- */

static void check_answer(const char *command, const char *wanted, int line)
{
    char *answer = ask_shown(command, command, line);

    test_check(strcmp(answer, wanted) == 0, __FILE__, line, command);
    if (strcmp(answer, wanted) != 0)
        test_print(answer);
}
#define ANSWERS(command, wanted) check_answer(command, wanted, __LINE__)

static bool wifi_has(const char *wanted)
{
    return strstr(ASK("wifi"), wanted) != NULL;
}

/* It may still be on its way there. */
#define WIFI_SHOWS(wanted)            \
    do {                              \
        WAIT_SOON(wifi_has(wanted));  \
        CHECK(wifi_has(wanted));      \
    } while (0)

/* Types a command, and waits for this. */
static void enter(const char *command, const char *wanted, int line)
{
    type(command);
    type("\r");
    check_expect(wanted, line);
}
#define ENTER(command, wanted) enter(command, wanted, __LINE__)

static void prompt(void)
{
    EXPECT("kshell> ");
}

/* ---- wifi ---- */

static void test_scan(void)
{
    ANSWERS("wifi", "not connected\n\nno network is known; wifi join adds one\n");
    char *answer = ASK("wifi scan");
    int signals[3];

    CHECK(sscanf(answer, "Hearts %d dBm password\nCafe %d dBm open\nNeighbor %d dBm password\n", &signals[0],
                 &signals[1], &signals[2]) == 3);
    CHECK(signals[0] > signals[1] && signals[1] > signals[2]);
    CHECK(strstr(answer, "Hearts     -4") && strstr(answer, " dBm  password\nCafe       -6"));
    CHECK(!strstr(answer, "known"));
}

static void test_refused(void)
{
    static const char usage[] = "usage: wifi, wifi scan, wifi join NAME or wifi forget NAME\n";
    static const char needs[] = "wifi join needs somebody at the keys\n";

    ANSWERS("wifi join Hearts", needs);
    ANSWERS("wifi join Hearts hidden", needs);
    ANSWERS("wifi forget Hearts Cafe", usage);
    ANSWERS("wifi join", needs);
    ANSWERS("wifi forget", usage);
    ANSWERS("wifi scan Hearts", usage);
    ANSWERS("wifi nothing", usage);
    ANSWERS("wifi forget Hearts", "Hearts isn't known; wifi lists those that are\n");
    ANSWERS("wifi forget a/~b", "a/~b isn't known; wifi lists those that are\n");
    ANSWERS("wifi forget \"\"", "the name of a network has 1 to 32 bytes\n");
    ANSWERS("wifi forget 123456789012345678901234567890123", "the name of a network has 1 to 32 bytes\n");
}

static void test_open_network(void)
{
    ENTER("wifi join Cafe", "Connected: ");
    prompt();
    WIFI_SHOWS("Cafe: connected, -6");
    WIFI_SHOWS("\nknown networks:\nCafe  connected\n"); /* and saved */
}

static void test_password(void)
{
    /* Esc while typing, and a password that is too long. */
    ENTER("wifi join Hearts", "Password: ");
    type("abc");
    EXPECT("Password: ***");
    type("\033");
    EXPECT("nothing was changed\n");
    prompt();
    ENTER("wifi join Hearts", "Password: ");
    ENTER("1234567890123456789012345678901234567890123456789012345678901234", "a password has at most 63 bytes\n");
    prompt();
    CHECK(!wifi_has("Hearts"));

    ENTER("wifi join Hearts", "Password: ");
    ENTER(WRONG, "Hearts: wrong password\n");
    prompt();
    CHECK(!wifi_has("Hearts"));
    WIFI_SHOWS("Cafe: connected, "); /* back */

    ENTER("wifi join Hearts", "Password: ");
    ENTER(PASSWORD, "Joining Hearts... ");
    EXPECT("Connected: ");
    prompt();
    WIFI_SHOWS("Hearts: connected, -4");
    WIFI_SHOWS("\nknown networks:\nCafe    away\nHearts  connected\n");
    CHECK(strstr(ASK("wifi scan"), " dBm  password  known\nCafe "));
}

static void test_cancelled(void)
{
    ENTER("wifi join Neighbor", "Password: ");
    ENTER(WRONG, "Joining Neighbor... ");
    type("\033");
    EXPECT("cancelled, Neighbor wasn't joined\n");
    prompt();
    CHECK(!wifi_has("Neighbor"));
    WIFI_SHOWS("Hearts: connected, ");

    /* During the search, for one that isn't there; and with Ctrl-C. */
    ENTER("wifi join Nowhere", "Looking for Nowhere... ");
    type("\x03");
    EXPECT("nothing was changed\n");
    prompt();
}

static void test_not_found(void)
{
    ENTER("wifi join \"No where\"", "Password: "); /* it may be hidden */
    ENTER(WRONG, "No where: network not in range\n");
    prompt();
    CHECK(!wifi_has("No where"));
    WIFI_SHOWS("Hearts: connected, ");
}

static void test_known(void)
{
    static const char known[] = "Hearts is known, and is joined by itself. Type a new password, or Esc.\n";

    ENTER("wifi join Hearts", known);
    EXPECT("Password: ");
    type("\033");
    EXPECT("nothing was changed\n");
    prompt();
    ENTER("wifi join Hearts", known);
    EXPECT("Password: ");
    ENTER(WRONG, "Hearts: wrong password; it keeps the old password\n");
    prompt();
    WIFI_SHOWS("Hearts: connected, ");

    ENTER("wifi join Hearts", known);
    EXPECT("Password: ");
    ENTER(WRONG, "Joining Hearts... ");
    type("\033");
    EXPECT("Hearts is still known, and the new password is still being tried\n");
    prompt();
    WIFI_SHOWS("Hearts: connected, ");
}

static void test_tab(void)
{
    type("wifi jo\tHea\t");
    EXPECT("wifi join Hearts ");
    type("\025wifi forget Ca\t");
    EXPECT("wifi forget Cafe ");
    type("\025wifi join Nei\t"); /* found by the last search */
    EXPECT("wifi join Neighbor ");
    type("\025");
}

static void test_radio_off(void)
{
    static const char off[] = "Wi-Fi is off: set net.wifi_on yes\n";

    ASK("set net.wifi_on no");
    WIFI_SHOWS("Wi-Fi is off: set net.wifi_on yes\n\nknown networks:\nCafe    away\nHearts  away\n");
    ANSWERS("wifi scan", off);
    ENTER("wifi join Hearts", off);
    prompt();
    ANSWERS("wifi forget Cafe", "Cafe is forgotten\n");
    ASK("set net.wifi_on yes");
    WIFI_SHOWS("Hearts: connected, ");
    ANSWERS("wifi forget Hearts", "Hearts is forgotten\n");
    WIFI_SHOWS("not connected\n\nno network is known");
}

/* All that kshell wrote until here, the log and what Up brings back. */
static void test_secrecy(void)
{
    ASK("log");
    type("\033[A");
    EXPECT("kshell> wifi join Hearts");
    type("\025");
    CHECK(!strstr(text, PASSWORD) && !strstr(text, WRONG));
}

static void test_no_wifi(void)
{
    ASK("do test lose");
    ANSWERS("wifi", "there is no Wi-Fi\n");
    ANSWERS("wifi scan", "there is no Wi-Fi\n");
    ANSWERS("wifi forget Hearts", "there is no Wi-Fi\n");
    ENTER("wifi join Hearts", "there is no Wi-Fi\n");
    prompt();
}

/* ---- ping ---- */

static void test_ping(void)
{
    ANSWERS("ping a/b", "a/b: not a name or address\n");
    CHECK(strncmp(ASK("ping no-such-name.invalid"), "no-such-name.invalid: ", 22) == 0);

    char *answer = ASK("ping localhost");
    if (strstr(answer, "not supported")) {
        test_print("this PC doesn't allow ping: not tested\n");
        return;
    }
    CHECK(strncmp(answer, "localhost: 127.0.0.1\n", 21) == 0);
    /* Far from 1 ms on an idle PC, but a busy one may take many times that. */
    unsigned least = 1000, average = 1000;
    char *summary = strstr(answer, "\n4 sent, 4 answered: least ");
    CHECK(summary && sscanf(summary, " 4 sent, 4 answered: least %u.%*u ms, average %u.", &least, &average) == 2);
    CHECK(least <= average && average < 100);

    ENTER("ping 127.0.0.1", "127.0.0.1. Esc ends\n");
    EXPECT(" ms\n");
    EXPECT(" ms\n");
    type("\033");
    EXPECT(" answered: least ");
    prompt();
}

void kernel_main(void)
{
    if (getenv("TEST_CASE")) {
        run_computer();
        return;
    }
    start_with_link();
    test_scan();
    test_refused();
    test_open_network();
    test_password();
    test_cancelled();
    test_not_found();
    test_known();
    test_tab();
    test_radio_off();
    test_secrecy();
    test_ping();
    test_no_wifi();
    end_with_link();
    test_end();
}
